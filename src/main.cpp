#include <Arduino.h>
#include <TFT_eSPI.h>
#include <SPI.h>
#include <SD.h>
#include <Preferences.h>
#include <AudioFileSourceSD.h>
#include <AudioGeneratorMP3.h>
#include <AudioGeneratorWAV.h>
#include <AudioOutputI2S.h>
#include <driver/i2s.h>
#include <math.h>
#include "bt_audio.h"
#include "audio_tone.h"

namespace {
TFT_eSPI panel;
TFT_eSprite lcd(&panel);
Preferences prefs;
constexpr int TCLK=25, TIN=32, TOUT=39, TCS=33, TIRQ=36;
constexpr int SDCS=5, BL=21;
constexpr uint16_t BG=0x1085, PANEL=0x210C, CARD=0x31B0, INK=0xEF9F;
constexpr uint16_t MUTED=0x9D3A, PINK=0xFA7C, CYAN=0x4F3E, LINE=0x422D;
constexpr int MAX_TRACKS=80;
String paths[MAX_TRACKS];
int count=0, selected=0, listPage=0, volume=65;
bool cardReady=false, paused=false, calibrating=false, held=false;
bool shuffle=false, repeatAll=false;
enum Screen { PLAYER, LIBRARY, SETTINGS, BLUETOOTH };
Screen screen=PLAYER;
AudioFileSourceSD *source=nullptr;
AudioOutput *output=nullptr;
AudioGenerator *decoder=nullptr;
uint32_t lastProgress=0;
uint32_t releaseStarted=0;
int drawnPercent=-1;
bool useBluetooth=false;
bool fadingPause=false, speakerSuspended=false;
float currentGain=0;
uint32_t gainTick=0,btRevision=0;
bool lastConnected=false;
btAudio::Device btDevices[8];
int btCount=0,btPage=0;
bool pendingTap=false;
bool tapAnimated=false;
int pendingX=0,pendingY=0;
uint32_t tapTime=0;
// Keep the I2S driver owned by the DAC object until its destructor runs.
// The library's default stop() clears i2sOn before the destructor can uninstall.
class SpeakerOutput : public AudioOutputI2S {
public:
  SpeakerOutput() : AudioOutputI2S(0,AudioOutputI2S::INTERNAL_DAC) {
    SetOutputModeMono(true);
  }
  bool stop() override {
    i2s_zero_dma_buffer(I2S_NUM_0);
    return true;
  }
  void suspend() {
    // Hold the analog output at its midpoint while the I2S stream is stopped.
    i2s_stop(I2S_NUM_0);
    i2s_set_dac_mode(I2S_DAC_CHANNEL_DISABLE);
    dacWrite(26,128);
  }
  void resume() {
    // Prime the DMA queue with signed silence before reconnecting the DAC.
    i2s_start(I2S_NUM_0);
    uint32_t center[128];
    for(auto &s:center) s=0x80008000;
    for(int i=0;i<10;i++) {
      size_t written=0;
      if(i2s_write(I2S_NUM_0,center,sizeof(center),&written,pdMS_TO_TICKS(50))!=ESP_OK) break;
    }
    i2s_set_dac_mode(I2S_DAC_CHANNEL_RIGHT_EN);
  }
};
SpeakerOutput *speaker=nullptr;
struct Calibration { float a,b,c,d,e,f; };
Calibration cal{};
int samples[3][2], calStep=0;
const int targets[3][2]={{30,35},{290,35},{160,205}};

uint16_t touchRead(uint8_t command) {
  digitalWrite(TCS,LOW);
  shiftOut(TIN,TCLK,MSBFIRST,command);
  uint16_t v=shiftIn(TOUT,TCLK,MSBFIRST);
  v=(v<<8)|shiftIn(TOUT,TCLK,MSBFIRST);
  digitalWrite(TCS,HIGH);
  return (v>>3)&0x0FFF;
}
bool rawTouch(int &x,int &y) {
  if(digitalRead(TIRQ)!=LOW) return false;
  pinMode(TCLK,OUTPUT);
  digitalWrite(TCLK,LOW);
  int xs[3],ys[3];
  for(int i=0;i<3;i++){xs[i]=touchRead(0xD0);ys[i]=touchRead(0x90);}
  if(abs(xs[0]-xs[1])>250 || abs(ys[0]-ys[1])>250) return false;
  x=(xs[0]+xs[1]+xs[2])/3; y=(ys[0]+ys[1]+ys[2])/3;
  return x>100 && x<4000 && y>100 && y<4000;
}
void label(const String &s,int x,int y,uint16_t color=INK,int font=2) {
  lcd.setTextColor(color); lcd.setTextDatum(TL_DATUM);
  lcd.drawString(s,x,y,font);
}
String title(int index) {
  if(index<0 || index>=count) return "Geen track";
  String s=paths[index]; s=s.substring(s.lastIndexOf('/')+1);
  int dot=s.lastIndexOf('.'); if(dot>0) s=s.substring(0,dot);
  return s;
}
String shortText(String s,int n) {
  if((int)s.length()>n) return s.substring(0,n-2)+"..";
  return s;
}
void box(int x,int y,int w,int h,uint16_t color=PANEL) {
  lcd.fillRoundRect(x,y,w,h,9,color);
}
void mascot(int x,int y) {
  // Original geometric character artwork, drawn at display resolution.
  lcd.fillRoundRect(x,y,104,126,12,CARD);
  lcd.drawCircle(x+52,y+57,43,LINE);
  lcd.drawCircle(x+52,y+57,39,PINK);
  lcd.fillTriangle(x+12,y+123,x+52,y+75,x+94,y+123,CYAN);
  lcd.fillTriangle(x+29,y+91,x+52,y+111,x+72,y+91,BG);
  lcd.fillRoundRect(x+24,y+22,58,66,23,0xF5D4);
  lcd.fillTriangle(x+13,y+66,x+19,y+26,x+59,y+12,PINK);
  lcd.fillTriangle(x+17,y+32,x+58,y+10,x+88,y+38,PINK);
  lcd.fillTriangle(x+59,y+12,x+89,y+34,x+83,y+75,0xB9FA);
  lcd.fillTriangle(x+19,y+32,x+41,y+26,x+22,y+56,PINK);
  lcd.fillTriangle(x+34,y+24,x+61,y+23,x+37,y+44,PINK);
  lcd.fillTriangle(x+53,y+22,x+72,y+28,x+53,y+39,PINK);
  lcd.fillRoundRect(x+30,y+47,15,19,6,0xFFFF);
  lcd.fillRoundRect(x+59,y+47,15,19,6,0xFFFF);
  lcd.fillRoundRect(x+34,y+50,9,15,4,0x424B);
  lcd.fillRoundRect(x+62,y+50,9,15,4,0x424B);
  lcd.fillCircle(x+37,y+52,2,0xFFFF); lcd.fillCircle(x+65,y+52,2,0xFFFF);
  lcd.drawFastHLine(x+47,y+76,10,0xB2CA);
  lcd.drawFastHLine(x+25,y+69,8,PINK); lcd.drawFastHLine(x+72,y+69,8,PINK);
  lcd.fillCircle(x+12,y+15,2,CYAN); lcd.fillCircle(x+92,y+89,2,PINK);
}
void header(const String &name) {
  lcd.fillSprite(BG); lcd.fillRect(0,0,320,30,PANEL);
  label("NEKO / POD",10,5,CYAN);
  label(name,205,5,INK);
}
void nav() {
  const char *names[]={"Speler","Muziek","Instell."};
  for(int i=0;i<3;i++){
    int x=i*106+3;
    bool active=screen==i || (screen==BLUETOOTH && i==SETTINGS);
    box(x,204,102,33,active?CARD:PANEL);
    if(active) lcd.drawFastHLine(x+20,205,62,PINK);
    label(names[i],x+16,212,active?CYAN:MUTED);
  }
  lcd.pushSprite(0,0);
}
int trackPercent() {
  int pct=0;
  if(source && source->getSize()) pct=min(100,(int)((uint64_t)source->getPos()*100/source->getSize()));
  return pct;
}
void progress(bool flush=false) {
  int pct=trackPercent();
  drawnPercent=pct;
  lcd.fillRoundRect(125,112,183,7,3,LINE);
  if(pct>0) lcd.fillRoundRect(125,112,max(6,183*pct/100),7,3,CYAN);
  lcd.fillRect(125,123,180,17,BG);
  label(source ? String(pct)+"%" : "Klaar",125,123,MUTED,1);
  if(flush) lcd.pushSprite(125,112,125,112,183,28);
}
void player() {
  header("Speler"); mascot(8,38);
  label(shortText(title(selected),16),125,39,INK);
  label(useBluetooth && !btAudio::connected() ? "Bluetooth niet verbonden" :
        count ? (paused?"Gepauzeerd":decoder?"Speelt":"Geselecteerd") :
        (cardReady?"Geen muziek":"Plaats microSD"),125,67,MUTED,1);
  label("ANIME EDITION",125,86,PINK,1);
  progress();
  box(125,143,86,22,shuffle?CARD:PANEL);
  box(219,143,89,22,repeatAll?CARD:PANEL);
  label(shuffle?"Shuffle ON":"Shuffle",134,149,shuffle?CYAN:MUTED,1);
  label(repeatAll?"Herhaal ON":"Herhaal",228,149,repeatAll?CYAN:MUTED,1);
  box(8,171,94,28); label("< Vorige",19,175);
  box(108,171,103,28,CARD); label(decoder&&!paused?"Pauze":"Speel",124,175,CYAN);
  box(217,171,95,28); label("Volgende >",222,175);
  nav();
}
void library() {
  header("Muziek");
  if(!count) {
    label(cardReady?"Geen MP3- of WAV-bestanden.":"Geen microSD gevonden.",15,65);
    label("Zet muziek in /Music of op de kaart.",15,94,MUTED,1);
    box(15,120,115,32); label("Opnieuw",28,124,CYAN);
  } else {
    for(int row=0;row<4;row++){
      int i=listPage*4+row; if(i>=count) break;
      box(8,35+row*34,304,31,i==selected?CARD:PANEL);
      label(String(i+1)+". "+shortText(title(i),29),18,38+row*34,i==selected?CYAN:INK);
    }
    box(8,174,90,25); label("< Terug",16,176);
    label(String(listPage+1)+"/"+String((count+3)/4),139,179,MUTED,1);
    box(222,174,90,25); label("Verder >",229,176);
  }
  nav();
}
void settings() {
  header("Instell.");
  label("Volume",14,34,MUTED,1);
  box(15,45,45,30); label("-",31,48,CYAN);
  label(String(volume)+"%",132,49,INK);
  box(260,45,45,30); label("+",276,48,CYAN);
  box(15,82,140,30,!useBluetooth?CARD:PANEL);
  box(165,82,140,30,useBluetooth?CARD:PANEL);
  label("Speaker",43,86,!useBluetooth?CYAN:INK);
  label("Bluetooth",190,86,useBluetooth?CYAN:INK);
  box(15,119,290,26); label(btAudio::connected()?"Bluetooth verbonden":"Bluetooth koppelen",27,120);
  box(15,151,290,23); label("Scherm kalibreren",27,151);
  box(15,178,290,23); label("Muziekkaart opnieuw lezen",27,178);
  nav();
}
void bluetoothScreen() {
  header("Bluetooth");
  label(btAudio::connected()?"Verbonden":"Zoekt naar audio...",12,33,CYAN,1);
  if(!btCount) label("Zet je koptelefoon in koppelstand.",12,65,MUTED);
  for(int row=0;row<4;row++) {
    int i=btPage*4+row;
    if(i>=btCount) break;
    box(8,48+row*34,304,31,PANEL);
    label(shortText(String(btDevices[i].name),29),18,50+row*34,INK);
  }
  box(8,184,90,18); label("< Terug",16,184,CYAN,1);
  box(222,184,90,18); label("Verder >",229,184,CYAN,1);
  nav();
}
void render() {
  if(screen==PLAYER) player(); else if(screen==LIBRARY) library();
  else if(screen==SETTINGS) settings(); else bluetoothScreen();
}
void calibrationScreen() {
  lcd.fillSprite(BG); label("Raak het kruis aan",14,5,CYAN);
  int x=targets[calStep][0],y=targets[calStep][1];
  lcd.drawCircle(x,y,12,PINK); lcd.drawFastHLine(x-15,y,31,INK);
  lcd.drawFastVLine(x,y-15,31,INK);
  lcd.pushSprite(0,0);
}
void startCalibration() {calibrating=true; calStep=0; calibrationScreen();}
bool solve() {
  float x1=samples[0][0],y1=samples[0][1],x2=samples[1][0],y2=samples[1][1];
  float x3=samples[2][0],y3=samples[2][1];
  float det=x1*(y2-y3)+x2*(y3-y1)+x3*(y1-y2);
  if(fabs(det)<10000) return false;
  auto coeff=[&](int axis,float &a,float &b,float &c){
    float z1=targets[0][axis],z2=targets[1][axis],z3=targets[2][axis];
    a=(z1*(y2-y3)+z2*(y3-y1)+z3*(y1-y2))/det;
    b=(z1*(x3-x2)+z2*(x1-x3)+z3*(x2-x1))/det;
    c=(z1*(x2*y3-x3*y2)+z2*(x3*y1-x1*y3)+z3*(x1*y2-x2*y1))/det;
  };
  coeff(0,cal.a,cal.b,cal.c); coeff(1,cal.d,cal.e,cal.f); return true;
}
void stopTrack() {
  if(decoder) {decoder->stop(); delete decoder; decoder=nullptr;}
  if(source) {delete source; source=nullptr;}
  if(output) {output->stop(); delete output; output=nullptr;}
  speaker=nullptr; paused=false; fadingPause=false; speakerSuspended=false;
}
void playTrack(int i) {
  stopTrack();
  if(!count) return;
  selected=(i+count)%count;
  source=new AudioFileSourceSD(paths[selected].c_str());
  if(!source || !source->isOpen()) {stopTrack(); return;}
  AudioOutput *sink=nullptr;
  if(useBluetooth) {
    if(!btAudio::connected()) {stopTrack(); return;}
    sink=new btAudio::PcmOutput();
  } else {
    speaker=new SpeakerOutput(); sink=speaker;
  }
  output=new ToneOutput(sink);
  currentGain=0; output->SetGain(0);
  String ext=paths[selected]; ext.toLowerCase();
  if(ext.endsWith(".mp3")) decoder=new AudioGeneratorMP3();
  else decoder=new AudioGeneratorWAV();
  if(!decoder->begin(source,output)) {stopTrack(); return;}
  // The CYD speaker amplifier is connected to DAC2 (GPIO26).
  if(!useBluetooth) i2s_set_dac_mode(I2S_DAC_CHANNEL_RIGHT_EN);
}
void scanDir(const char *dir) {
  File root=SD.open(dir);
  if(!root || !root.isDirectory()) return;
  for(File f=root.openNextFile();f && count<MAX_TRACKS;f=root.openNextFile()){
    if(!f.isDirectory()){
      String p=f.path(); String lower=p; lower.toLowerCase();
      if(lower.endsWith(".mp3") || lower.endsWith(".wav")) paths[count++]=p;
    }
    f.close();
  }
  root.close();
}
void scanCard() {
  stopTrack(); count=0; selected=0; listPage=0;
  SD.end();
  SPI.begin(18,19,23,SDCS);
  cardReady=SD.begin(SDCS,SPI,4000000);
  if(cardReady) {scanDir("/"); scanDir("/Music");}
}
void tap(int x,int y) {
  if(y>=202) {
    Screen next=x<107?PLAYER:x<213?LIBRARY:SETTINGS;
    if(screen!=next) {screen=next; render();}
    return;
  }
  if(screen==PLAYER && y>=140 && y<168 && x>=120) {
    if(x<215) {shuffle=!shuffle; prefs.putBool("shuffle",shuffle);}
    else {repeatAll=!repeatAll; prefs.putBool("repeat",repeatAll);}
    player();
  } else if(screen==PLAYER && y>=163) {
    if(x<105) playTrack(selected-1);
    else if(x>214) playTrack(selected+1);
    else if(decoder) {
      paused=!paused;
      if(paused) fadingPause=true;
      else {
        fadingPause=false;
        if(speaker && speakerSuspended) {
          speaker->resume(); speakerSuspended=false;
          currentGain=0; output->SetGain(0);
        }
      }
    }
    else playTrack(selected);
    player();
  } else if(screen==LIBRARY) {
    if(count && y>=35 && y<170) {
      int i=listPage*4+(y-35)/34;
      if(i<count && (y-35)/34<4) {playTrack(i); screen=PLAYER; render();}
    } else if(count && y>=170) {
      if(x<105 && listPage>0) listPage--;
      if(x>215 && (listPage+1)*4<count) listPage++;
      library();
    } else if(!count && y>=110 && y<160) {scanCard(); library();}
  } else if(screen==SETTINGS) {
    if(y>=43 && y<78) {
      if(x<90) volume=max(0,volume-5);
      if(x>230) volume=min(100,volume+5);
      prefs.putInt("volume",volume); settings();
    } else if(y>=80 && y<115) {
      bool next=x>=160;
      if(next!=useBluetooth) {
        stopTrack(); useBluetooth=next; prefs.putBool("bt",next);
        if(next) {
          uint8_t addr[6];
          if(prefs.getBytesLength("btaddr")==6) {
            prefs.getBytes("btaddr",addr,6); btAudio::restore(addr);
          }
          btAudio::start(); if(!btAudio::connected()) screen=BLUETOOTH;
        } else if(btAudio::active()) {
          // Restart the Bluetooth stack cleanly when returning to the DAC.
          ESP.restart();
        }
      }
      render();
    } else if(y>=117 && y<148) {
      btAudio::start(); screen=BLUETOOTH; btPage=0; render();
    } else if(y>=149 && y<176) startCalibration();
    else if(y>=177 && y<202) {scanCard(); settings();}
  } else if(screen==BLUETOOTH) {
    if(y>=48 && y<183) {
      int i=btPage*4+(y-48)/34;
      if(i<btCount && (y-48)/34<4) {
        stopTrack();
        prefs.putBytes("btaddr",btDevices[i].addr,6);
        useBluetooth=true; prefs.putBool("bt",true);
        ESP.restart();
      }
    } else if(y>=184) {
      if(x<105 && btPage>0) btPage--;
      if(x>215 && (btPage+1)*4<btCount) btPage++;
      bluetoothScreen();
    }
  }
}
void animatePress(int x,int y,bool inset=false) {
  int l=0,t=0,w=0,h=0;
  if(y>=204) {l=x<107?3:x<213?109:215; t=204; w=102; h=33;}
  else if(screen==PLAYER && y>=171 && y<200) {
    if(x<105) {l=8;w=94;} else if(x>214) {l=217;w=95;}
    else {l=108;w=103;}
    t=171;h=28;
  } else if(screen==PLAYER && y>=140 && y<168 && x>=125) {
    l=x<215?125:219; t=143; w=x<215?86:89; h=22;
  } else if(screen==SETTINGS) {
    if(y>=45 && y<78 && (x<90 || x>230)) {
      l=x<90?15:260;t=45;w=45;h=30;
    } else if(y>=82 && y<112) {l=x<160?15:165;t=82;w=140;h=30;}
    else if(y>=119 && y<145) {l=15;t=119;w=290;h=26;}
    else if(y>=151 && y<174) {l=15;t=151;w=290;h=23;}
    else if(y>=178 && y<201) {l=15;t=178;w=290;h=23;}
  } else if(screen==LIBRARY && y>=35 && y<170 && count) {
    l=8;t=35+((y-35)/34)*34;w=304;h=31;
  } else if(screen==BLUETOOTH && y>=48 && y<183 && btCount) {
    l=8;t=48+((y-48)/34)*34;w=304;h=31;
  }
  if(!w) return;
  int d=inset?3:1;
  lcd.drawRoundRect(l+d,t+d,w-2*d,h-2*d,5,inset?PINK:CYAN);
  lcd.pushSprite(l,t,l,t,w,h);
}
}

void setup() {
  Serial.begin(115200);
  pinMode(BL,OUTPUT); digitalWrite(BL,HIGH);
  pinMode(TCS,OUTPUT); digitalWrite(TCS,HIGH);
  pinMode(TCLK,OUTPUT); digitalWrite(TCLK,LOW);
  pinMode(TIN,OUTPUT); pinMode(TOUT,INPUT); pinMode(TIRQ,INPUT);
  panel.init(); panel.setRotation(1);
  lcd.setColorDepth(8);
  if(!lcd.createSprite(320,240)) {
    panel.fillScreen(TFT_BLACK);
    panel.setTextColor(TFT_WHITE); panel.drawString("Geheugen tekort",10,10,2);
    while(true) delay(1000);
  }
  lcd.setTextWrap(false);
  prefs.begin("nekopod",false);
  volume=constrain(prefs.getInt("volume",65),0,100);
  volume=(volume/5)*5;
  useBluetooth=prefs.getBool("bt",false);
  if(useBluetooth) {
    uint8_t addr[6];
    if(prefs.getBytesLength("btaddr")==6) {
      prefs.getBytes("btaddr",addr,6); btAudio::restore(addr);
    }
    btAudio::start();
  }
  shuffle=prefs.getBool("shuffle",false); repeatAll=prefs.getBool("repeat",false);
  bool hasCal=prefs.getBytesLength("cal")==sizeof(cal);
  if(hasCal) prefs.getBytes("cal",&cal,sizeof(cal));
  scanCard();
  if(hasCal) render(); else startCalibration();
}
void loop() {
  if(useBluetooth && decoder && !btAudio::connected()) {
    stopTrack(); if(screen==PLAYER && !calibrating) player();
  }
  if(output && millis()-gainTick>=12) {
    gainTick=millis();
    // The small onboard amplifier needs substantially more headroom.
    // Keep Bluetooth's digital output level independent of the speaker.
    const float maxGain=useBluetooth?0.85f:0.25f;
    float goal=paused?0.0f:powf(volume/100.0f,1.25f)*maxGain;
    if(currentGain<goal) currentGain=min(goal,currentGain+0.015f);
    else if(currentGain>goal) currentGain=max(goal,currentGain-0.015f);
    output->SetGain(currentGain);
  }
  if(paused && fadingPause && currentGain<=0.0f) {
    fadingPause=false;
    if(speaker) {speaker->suspend(); speakerSuspended=true;}
  }
  uint32_t rev=0;
  int n=btAudio::snapshot(btDevices,rev);
  bool connected=btAudio::connected();
  if(n!=btCount || rev!=btRevision || connected!=lastConnected) {
    btCount=n; btRevision=rev; lastConnected=connected;
    if(screen==BLUETOOTH || screen==SETTINGS) render();
  }
  if(decoder && (!paused || fadingPause)) {
    if(!decoder->isRunning() || !decoder->loop()) {
      if(paused) {
        stopTrack(); if(screen==PLAYER && !calibrating) player();
        return;
      }
      int next=selected+1;
      if(shuffle && count>1) next=(selected+1+random(count-1))%count;
      stopTrack();
      if(next<count) playTrack(next);
      else if(repeatAll && count) playTrack(0);
      if(screen==PLAYER && !calibrating) player();
    }
  }
  if(decoder && paused && !fadingPause && output && !speaker) {
    for(int i=0;i<128;i++) {
      int16_t silence[2]={0,0};
      if(!output->ConsumeSample(silence)) break;
    }
  }
  int rx,ry;
  bool down=rawTouch(rx,ry);
  if(down) releaseStarted=0;
  if(down && !held) {
    held=true;
    if(calibrating) {
      samples[calStep][0]=rx; samples[calStep][1]=ry;
      if(++calStep==3) {
        if(solve()) {prefs.putBytes("cal",&cal,sizeof(cal)); calibrating=false; render();}
        else {calStep=0; calibrationScreen();}
      } else calibrationScreen();
    } else {
      int x=round(cal.a*rx+cal.b*ry+cal.c), y=round(cal.d*rx+cal.e*ry+cal.f);
      if(x>=0 && x<320 && y>=0 && y<240 && !pendingTap) {
        animatePress(x,y); pendingX=x; pendingY=y;
        pendingTap=true; tapAnimated=false; tapTime=millis();
      }
    }
  }
  if(!down && held) {
    if(!releaseStarted) releaseStarted=millis();
    else if(millis()-releaseStarted>45) {held=false; releaseStarted=0;}
  }
  if(pendingTap && !tapAnimated && millis()-tapTime>=35) {
    animatePress(pendingX,pendingY,true); tapAnimated=true;
  }
  if(pendingTap && millis()-tapTime>=90) {
    pendingTap=false; tap(pendingX,pendingY);
    // Restore any highlight left on the old screen.
    if(!calibrating) render();
  }
  if(screen==PLAYER && !calibrating && millis()-lastProgress>800) {
    lastProgress=millis();
    if(trackPercent()!=drawnPercent) progress(true);
  }
  delay(2);
}
