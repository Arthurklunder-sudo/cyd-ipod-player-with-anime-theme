#pragma once
#include <AudioOutput.h>
#include <math.h>

// Tone and gain processing before either the DAC or Bluetooth output.
class ToneOutput : public AudioOutput {
  AudioOutput *sink;
  float gain=0, lowAlpha=0.025f, highAlpha=0.65f;
  float bass[2]={0,0}, smooth[2]={0,0};
public:
  explicit ToneOutput(AudioOutput *destination) : sink(destination) {
    sink->SetGain(1.0f);
  }
  ~ToneOutput() override { delete sink; }
  bool SetGain(float value) override {
    gain=constrain(value,0.0f,1.0f); return true;
  }
  bool SetRate(int hz) override {
    if(hz<8000 || hz>96000) return false;
    lowAlpha=1.0f-expf(-2.0f*PI*180.0f/hz);
    highAlpha=1.0f-expf(-2.0f*PI*7000.0f/hz);
    bass[0]=bass[1]=smooth[0]=smooth[1]=0;
    return sink->SetRate(hz);
  }
  bool SetBitsPerSample(int bits) override {
    return AudioOutput::SetBitsPerSample(bits) && sink->SetBitsPerSample(16);
  }
  bool SetChannels(int n) override {
    return AudioOutput::SetChannels(n) && sink->SetChannels(2);
  }
  bool begin() override { return sink->begin(); }
  bool stop() override { return sink->stop(); }
  void flush() override { sink->flush(); }
  bool ConsumeSample(int16_t sample[2]) override {
    int16_t input[2]={sample[0],sample[1]};
    MakeSampleStereo16(input);
    float nextBass[2],nextSmooth[2];
    int16_t result[2];
    for(int c=0;c<2;c++) {
      float x=input[c];
      nextBass[c]=bass[c]+lowAlpha*(x-bass[c]);
      // Reduce low frequencies by about 9 dB, retaining the midrange.
      float reduced=x-0.65f*nextBass[c];
      nextSmooth[c]=smooth[c]+highAlpha*(reduced-smooth[c]);
      float scaled=nextSmooth[c]*gain;
      result[c]=(int16_t)constrain(scaled,-32767.0f,32767.0f);
    }
    // A full output buffer may reject this sample. Commit filter state only
    // after acceptance so a retry does not filter the same sample twice.
    if(!sink->ConsumeSample(result)) return false;
    for(int c=0;c<2;c++) {bass[c]=nextBass[c];smooth[c]=nextSmooth[c];}
    return true;
  }
};
