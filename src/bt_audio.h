#pragma once
#include <BluetoothA2DPSource.h>
#include <AudioOutput.h>

// Single producer (decoder) and single consumer (Bluetooth audio task).
namespace btAudio {
constexpr uint32_t CAP=2048;
struct Stereo { int16_t l,r; };
static Stereo pcm[CAP];
static uint32_t writePos=0,readPos=0;
static BluetoothA2DPSource *radio=nullptr;
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
struct Device { char name[64]; uint8_t addr[6]; };
static Device devices[8], target{};
static int deviceCount=0;
static bool targetSet=false;
static uint32_t revision=0;
static void clear() {
  portENTER_CRITICAL(&mux); readPos=writePos=0; portEXIT_CRITICAL(&mux);
}
static int32_t readAudio(uint8_t *dest,int32_t len) {
  memset(dest,0,len);
  portENTER_CRITICAL(&mux);
  int n=min((uint32_t)(len/sizeof(Stereo)),writePos-readPos);
  for(int i=0;i<n;i++) {
    Stereo s=pcm[(readPos++)%CAP];
    memcpy(dest+i*sizeof(Stereo),&s,sizeof(s));
  }
  portEXIT_CRITICAL(&mux);
  return len;
}
static bool found(const char *name,esp_bd_addr_t addr,int) {
  bool match=false;
  portENTER_CRITICAL(&mux);
  int i=0;
  while(i<deviceCount && memcmp(devices[i].addr,addr,6)) i++;
  if(i==deviceCount && deviceCount<8) {
    memset(&devices[i],0,sizeof(Device));
    strncpy(devices[i].name,name && *name?name:"Bluetooth audio",63);
    memcpy(devices[i].addr,addr,6); deviceCount++; revision++;
  }
  match=targetSet && !memcmp(target.addr,addr,6);
  portEXIT_CRITICAL(&mux);
  return match;
}
static void start() {
  if(radio) return;
  radio=new BluetoothA2DPSource();
  radio->set_local_name("NekoPod");
  radio->set_auto_reconnect(false);
  radio->set_ssid_callback(found);
  radio->start_raw(readAudio);
}
static int snapshot(Device *out,uint32_t &version) {
  portENTER_CRITICAL(&mux);
  int n=deviceCount; memcpy(out,devices,n*sizeof(Device)); version=revision;
  portEXIT_CRITICAL(&mux); return n;
}
static void choose(const Device &d) {
  portENTER_CRITICAL(&mux); target=d; targetSet=true; portEXIT_CRITICAL(&mux);
  if(radio && radio->is_connected()) radio->disconnect();
}
static void restore(const uint8_t *addr) {
  Device d{}; memcpy(d.addr,addr,6); choose(d);
}
static bool connected() { return radio && radio->is_connected(); }
static bool active() { return radio!=nullptr; }
class PcmOutput : public AudioOutput {
  uint32_t phase=0;
public:
  bool begin() override { phase=0; clear(); return true; }
  bool stop() override { clear(); return true; }
  bool SetRate(int hz) override {
    if(hz<8000 || hz>96000) return false;
    hertz=hz; phase=0; return true;
  }
  bool ConsumeSample(int16_t s[2]) override {
    if(!hertz) return false;
    uint32_t next=phase+44100, copies=next/hertz;
    MakeSampleStereo16(s);
    Stereo out{Amplify(s[0]),Amplify(s[1])};
    portENTER_CRITICAL(&mux);
    if(writePos-readPos+copies>CAP) {portEXIT_CRITICAL(&mux); return false;}
    for(uint32_t i=0;i<copies;i++) pcm[(writePos++)%CAP]=out;
    portEXIT_CRITICAL(&mux);
    phase=next%hertz; return true;
  }
};
}
