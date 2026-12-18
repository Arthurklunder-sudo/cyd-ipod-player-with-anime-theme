#include <Arduino.h>
#include <TFT_eSPI.h>
#include <SPI.h>
#include <SD.h>
#include <XPT2046_Touchscreen.h>
#include "AudioFileSourceSD.h"
#include "AudioGeneratorMP3.h"
#include "AudioOutputI2S.h"

static constexpr int SD_CS = 5;
static constexpr int TOUCH_CS = 33;
static constexpr int TOUCH_IRQ = 36;
static constexpr int SPEAKER_DAC_GPIO = 26; // CYD onboard amplifier input
static constexpr uint16_t BG = 0x1084;
static constexpr uint16_t PANEL = 0x2108;
static constexpr uint16_t ICE = 0xBFFF;
static constexpr uint16_t PINK = 0xF2B9;
static constexpr uint16_t LAVENDER = 0xD6DF;
static constexpr uint16_t MUTED = 0x9CF3;

TFT_eSPI tft;
SPIClass touchSPI(VSPI);
XPT2046_Touchscreen touch(TOUCH_CS, TOUCH_IRQ);
SPIClass sdSPI(VSPI);

AudioGeneratorMP3 *mp3 = nullptr;
AudioFileSourceSD *audioFile = nullptr;
AudioOutputI2S *audioOut = nullptr;

String tracks[80];
int trackCount = 0;
int currentTrack = 0;
int volumeLevel = 65;
bool shuffleMode = false;
bool repeatMode = false;
bool sdReady = false;
bool screenDirty = true;
uint32_t lastTouch = 0;

void stopPlayback() {
  if (mp3) { mp3->stop(); delete mp3; mp3 = nullptr; }
  if (audioFile) { delete audioFile; audioFile = nullptr; }
  if (audioOut) { delete audioOut; audioOut = nullptr; }
}

String shortName(String path) {
  int slash = path.lastIndexOf('/');
  String name = slash >= 0 ? path.substring(slash + 1) : path;
  if (name.length() > 25) name = name.substring(0, 22) + "...";
  return name;
}

void scanRoot() {
  trackCount = 0;
  File root = SD.open("/");
  if (!root) return;
  File entry = root.openNextFile();
  while (entry && trackCount < 80) {
    if (!entry.isDirectory()) {
      String name = String(entry.name());
      name.toLowerCase();
      if (name.endsWith(".mp3")) {
        String full = String("/") + shortName(entry.name());
        // Keep the original root filename, not the display-truncated title.
        String original = String(entry.name());
        if (!original.startsWith("/")) original = "/" + original;
        tracks[trackCount++] = original;
      }
    }
    entry.close();
    entry = root.openNextFile();
  }
  root.close();
}

void drawButton(int x, int y, int w, int h, const String &label, uint16_t color) {
  tft.fillRoundRect(x, y, w, h, 9, color);
  tft.drawRoundRect(x, y, w, h, 9, ICE);
  tft.setTextColor(TFT_BLACK, color);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(label, x + w / 2, y + h / 2, 2);
}

void drawScreen() {
  tft.fillScreen(BG);
  tft.fillRoundRect(8, 8, 224, 304, 16, PANEL);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(ICE, PANEL);
  tft.drawString("A L Y A  /  Q U I N T", 18, 17, 2);
  tft.setTextColor(PINK, PANEL);
  tft.drawString("CYD MUSIC PLAYER", 18, 39, 2);
  // Pastel album-art placeholder, drawn locally (no network required).
  tft.fillRoundRect(55, 70, 130, 105, 12, LAVENDER);
  tft.fillCircle(120, 115, 31, ICE);
  tft.fillCircle(120, 115, 22, PINK);
  tft.fillCircle(120, 115, 8, LAVENDER);
  tft.drawArc(120, 115, 44, 39, 205, 335, PINK, LAVENDER, true);
  tft.setTextColor(ICE, PANEL);
  tft.setTextDatum(MC_DATUM);
  String title = trackCount ? shortName(tracks[currentTrack]) : "Geen MP3 gevonden";
  tft.drawString(title, 120, 193, 2);
  tft.setTextColor(MUTED, PANEL);
  tft.drawString(sdReady ? String(trackCount) + " nummers op SD-kaart" : "SD-kaart niet gevonden", 120, 213, 1);

  drawButton(25, 235, 48, 36, "PREV", LAVENDER);
  drawButton(80, 231, 80, 44, (mp3 && mp3->isRunning()) ? "PAUSE" : "PLAY", PINK);
  drawButton(167, 235, 48, 36, "NEXT", LAVENDER);

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(ICE, PANEL);
  tft.drawString("VOL", 19, 284, 1);
  tft.drawRoundRect(49, 284, 142, 10, 5, ICE);
  tft.fillRoundRect(51, 286, (138 * volumeLevel) / 100, 6, 3, PINK);
  tft.setTextDatum(TR_DATUM);
  tft.drawString(String(volumeLevel) + "%", 213, 282, 1);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(MUTED, PANEL);
  tft.drawString(String(shuffleMode ? "SHUF ON" : "SHUF OFF") + "   " + (repeatMode ? "REPEAT ON" : "REPEAT OFF"), 19, 300, 1);
}

void startTrack(int index) {
  if (!sdReady || trackCount == 0) return;
  currentTrack = (index + trackCount) % trackCount;
  stopPlayback();
  audioFile = new AudioFileSourceSD(tracks[currentTrack].c_str());
  audioOut = new AudioOutputI2S(0, AudioOutputI2S::INTERNAL_DAC);
  audioOut->SetChannels(2);
  audioOut->SetGain((float)volumeLevel / 100.0f);
  mp3 = new AudioGeneratorMP3();
  if (!mp3->begin(audioFile, audioOut)) stopPlayback();
  screenDirty = true;
}

void nextTrack() {
  if (!trackCount) return;
  int next = shuffleMode ? random(trackCount) : currentTrack + 1;
  if (next >= trackCount && !repeatMode) { stopPlayback(); screenDirty = true; return; }
  startTrack(next);
}

void handleTouch() {
  if (!touch.touched() || millis() - lastTouch < 180) return;
  lastTouch = millis();
  TS_Point p = touch.getPoint();
  // Common XPT2046 raw range; rotate to portrait. Calibration may vary by board.
  int x = map(p.y, 250, 3850, 0, 240);
  int y = map(p.x, 300, 3800, 320, 0);
  x = constrain(x, 0, 239); y = constrain(y, 0, 319);
  if (y >= 230 && y < 280) {
    if (x < 78) startTrack(currentTrack - 1);
    else if (x < 163) {
      if (mp3 && mp3->isRunning()) stopPlayback();
      else startTrack(currentTrack);
    } else nextTrack();
  } else if (y >= 278 && y < 299) {
    volumeLevel = constrain(map(x, 49, 191, 0, 100), 0, 100);
    if (audioOut) audioOut->SetGain((float)volumeLevel / 100.0f);
    screenDirty = true;
  } else if (y >= 299) {
    if (x < 120) shuffleMode = !shuffleMode;
    else repeatMode = !repeatMode;
    screenDirty = true;
  }
}

void setup() {
  Serial.begin(115200);
  randomSeed(esp_random());
  tft.init();
  tft.setRotation(0);
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  touchSPI.begin(25, 39, 32, TOUCH_CS);
  touch.begin(touchSPI);
  touch.setRotation(1);
  sdSPI.begin(18, 19, 23, SD_CS);
  sdReady = SD.begin(SD_CS, sdSPI, 20000000);
  if (sdReady) scanRoot();
  drawScreen();
  Serial.println("CYD iPod Player beta 0.1 - Made by AI");
}

void loop() {
  if (mp3 && mp3->isRunning()) {
    if (!mp3->loop()) {
      stopPlayback();
      if (repeatMode || currentTrack + 1 < trackCount) nextTrack();
      screenDirty = true;
    }
  }
  handleTouch();
  if (screenDirty) { drawScreen(); screenDirty = false; }
  delay(2);
}
