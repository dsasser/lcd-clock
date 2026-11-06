// Speaker test: proves the wiring, the onboard amp (FM8002E) and the DAC.
// Build and flash with:  pio run -e speaker-test -t upload
// Then flash the clock back with: pio run -e e32r40t -t upload
//
// Plays four sounds at boot and on every BOOT button press (IO0):
//   1. 440 Hz from the ESP32's hardware tone generator (no CPU involved)
//   2. A sweep, 150 Hz to 3 kHz, to hear where the small speakers drop off
//   3. A short melody written sample by sample with dacWrite(), the same
//      way WAV playback will feed the DAC
//   4. /test.wav from flash (upload it first: pio run -e speaker-test -t uploadfs)
// Between sounds the amp stays on for a moment of silence: listen for hiss.

#include <Arduino.h>
#include <driver/dac.h>

#include "audio.h"
#include "config.h"
#include "display.h"

static LGFX lcd;

constexpr int PIN_DAC = 26;            // DAC channel 2 on the ESP32
constexpr int PIN_BOOT = 0;            // BOOT button, LOW when pressed
constexpr int SAMPLE_RATE = 16000;     // same as the planned WAV clips
constexpr uint16_t BG = TFT_BLACK, FG = TFT_WHITE, DIM = 0x7BEF;  // uint16_t = RGB565

static void show(const char* step, const char* detail) {
  lcd.fillScreen(BG);
  lcd.setTextDatum(middle_center);
  lcd.setTextColor(FG);
  lcd.setFont(&fonts::FreeSansBold18pt7b);
  lcd.drawString(step, 240, 130);
  lcd.setFont(&fonts::FreeSans12pt7b);
  lcd.setTextColor(DIM);
  lcd.drawString(detail, 240, 180);
  Serial.printf("%s: %s\n", step, detail);
}

static void ampOn() { digitalWrite(PIN_AMP_EN, LOW); }
static void ampOff() { digitalWrite(PIN_AMP_EN, HIGH); }

// Hardware cosine generator: the DAC makes the tone by itself.
static void hardwareTone(uint32_t hz, uint32_t ms) {
  dac_cw_config_t cw = {};
  cw.en_ch = DAC_CHANNEL_2;
  cw.scale = DAC_CW_SCALE_2;  // half amplitude; SCALE_1 is full
  cw.phase = DAC_CW_PHASE_0;
  cw.freq = hz;
  cw.offset = 0;
  dac_cw_generator_config(&cw);
  dac_cw_generator_enable();
  dac_output_enable(DAC_CHANNEL_2);
  delay(ms);
  dac_cw_generator_disable();
}

// Software samples: one dacWrite() per sample, paced to SAMPLE_RATE.
// A triangle wave keeps the math trivial; amplitude 60 around the midpoint 128.
static void softwareNote(float hz, uint32_t ms) {
  const uint32_t period_us = 1000000 / SAMPLE_RATE;
  const uint32_t samples = (uint32_t)SAMPLE_RATE * ms / 1000;
  float phase = 0, step = hz / SAMPLE_RATE;
  uint32_t next = micros();
  for (uint32_t i = 0; i < samples; i++) {
    float tri = phase < 0.5f ? phase * 4 - 1 : 3 - phase * 4;  // -1..1
    dacWrite(PIN_DAC, (uint8_t)(128 + 60 * tri));
    phase += step;
    if (phase >= 1) phase -= 1;
    next += period_us;
    while ((int32_t)(micros() - next) < 0) {
    }
  }
  dacWrite(PIN_DAC, 128);
}

static void silence(const char* step, uint32_t ms) {
  show(step, "amp on, silent: any hiss?");
  dacWrite(PIN_DAC, 128);
  delay(ms);
}

static void runTests() {
  ampOn();
  delay(50);

  show("1/4  Tone", "440 Hz, hardware generator");
  hardwareTone(440, 1500);
  silence("1/4  Tone", 1000);

  show("2/4  Sweep", "150 Hz to 3 kHz");
  for (uint32_t hz = 150; hz <= 3000; hz += 25) hardwareTone(hz, 18);
  silence("2/4  Sweep", 1000);

  show("3/4  Melody", "software samples at 16 kHz, like a WAV");
  const float notes[] = {523.25f, 659.25f, 783.99f, 1046.5f};  // C5 E5 G5 C6
  for (float hz : notes) softwareNote(hz, 220);
  softwareNote(783.99f, 180);
  softwareNote(1046.5f, 500);

  ampOff();
  delay(500);

  show("4/4  WAV from flash", "/test.wav");
  if (!audio::play("/test.wav")) show("4/4  WAV from flash", "failed: see serial log");

  show("Done", "press BOOT to play again");
}

void setup() {
  pinMode(PIN_AMP_EN, OUTPUT);
  ampOff();
  pinMode(PIN_BOOT, INPUT_PULLUP);
  Serial.begin(115200);

  lcd.init();
  lcd.setRotation(ROTATION);
  lcd.setBrightness(BRIGHTNESS);
  audio::begin();
  delay(500);
  runTests();
}

void loop() {
  if (digitalRead(PIN_BOOT) == LOW) {
    delay(30);  // debounce
    while (digitalRead(PIN_BOOT) == LOW) delay(10);
    runTests();
  }
  delay(20);
}
