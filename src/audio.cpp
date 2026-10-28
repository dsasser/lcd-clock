#include "audio.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <driver/dac.h>
#include <soc/rtc_io_reg.h>
#include <soc/sens_reg.h>

#include "config.h"

// How playback works:
//   - A hardware timer interrupts exactly sampleRate times a second (16,000
//     for our clips). Each interrupt takes one sample from a ring buffer and
//     writes it straight into the DAC register for IO26. The timer sets the
//     pace, so the speed is right by construction.
//   - A background task (core 0, away from loop() on core 1) reads the file
//     and keeps the ring buffer topped up, sleeping when it's full. So the
//     screen can animate while a clip plays.
//
// History, so nobody repeats it:
//   1. A busy loop timing every sample on the main core: correct speed, but it
//      froze everything else for the length of the clip.
//   2. I2S in "built-in DAC" mode with DMA: let the animation run, but played
//      about 5.5x too fast on this core (6.0 s clip in 1.08 s), and its setup
//      switched on DAC 1 on IO25, an I2C line, which hid the RTC (2026-10-28).
//   3. This: timer interrupt + ring buffer. No I2S, and IO25 is never touched.

namespace audio {

constexpr int RING = 4096;  // 256 ms at 16 kHz
static uint8_t ring[RING];
static volatile uint32_t head = 0;  // next slot the task writes
static volatile uint32_t tail = 0;  // next slot the interrupt reads

static hw_timer_t* timer = nullptr;
static TaskHandle_t task = nullptr;
static volatile bool playing = false;
static volatile bool stopRequested = false;
static char pendingPath[48];
static float pendingVolume = 1.0f;

// Write one 8-bit value to DAC channel 2 (IO26) by register, which is safe and
// quick inside an interrupt (the driver call isn't guaranteed to be).
static inline void IRAM_ATTR dacOut(uint8_t v) {
  SET_PERI_REG_BITS(RTC_IO_PAD_DAC2_REG, RTC_IO_PDAC2_DAC, v, RTC_IO_PDAC2_DAC_S);
}

static void IRAM_ATTR onTick() {
  if (tail != head) {
    dacOut(ring[tail % RING]);
    tail = tail + 1;
  } else {
    dacOut(128);  // buffer ran dry: hold the midpoint (silence), no click
  }
}

bool begin() {
  pinMode(PIN_AMP_EN, OUTPUT);
  digitalWrite(PIN_AMP_EN, HIGH);  // amp off until something plays
  // Uses the partition labeled "spiffs" in the default partition table.
  if (!LittleFS.begin(false)) {
    Serial.println("audio: LittleFS mount failed (run: pio run -t uploadfs)");
    return false;
  }
  dac_output_enable(DAC_CHANNEL_2);  // IO26 only; IO25 (I2C to the RTC) stays digital
  // The DAC's built-in tone generator ("CW") is selected after reset, and
  // while it is, writes to the value register are ignored: silence. The driver
  // call below clears that bit (dacWrite() did it on every call before);
  // clear it explicitly too, since dacOut() writes the register directly.
  dac_output_voltage(DAC_CHANNEL_2, 128);
  CLEAR_PERI_REG_MASK(SENS_SAR_DAC_CTRL2_REG, SENS_DAC_CW_EN2_M);
  dacOut(128);
  // Timer 0, divider 2: ticks at 80 MHz / 2 = 40 MHz, so 16 kHz is exactly 2500 ticks.
  timer = timerBegin(0, 2, true);
  timerAttachInterrupt(timer, &onTick, true);
  return true;
}

struct WavInfo {
  uint32_t sampleRate = 0;
  uint16_t channels = 0;
  uint16_t bits = 0;
  uint32_t dataBytes = 0;
};

// Walk the RIFF chunks until "data", leaving the file positioned at the samples.
static bool readHeader(File& f, WavInfo& w) {
  char id[4];
  uint32_t size;
  if (f.read((uint8_t*)id, 4) != 4 || memcmp(id, "RIFF", 4) != 0) return false;
  f.read((uint8_t*)&size, 4);
  if (f.read((uint8_t*)id, 4) != 4 || memcmp(id, "WAVE", 4) != 0) return false;

  while (f.read((uint8_t*)id, 4) == 4 && f.read((uint8_t*)&size, 4) == 4) {
    if (memcmp(id, "fmt ", 4) == 0) {
      uint16_t format;
      f.read((uint8_t*)&format, 2);
      f.read((uint8_t*)&w.channels, 2);
      f.read((uint8_t*)&w.sampleRate, 4);
      f.seek(f.position() + 6);  // byte rate (4) + block align (2)
      f.read((uint8_t*)&w.bits, 2);
      f.seek(f.position() + (size - 16));
      if (format != 1) return false;  // 1 = plain PCM
    } else if (memcmp(id, "data", 4) == 0) {
      w.dataBytes = size;
      return w.sampleRate > 0;
    } else {
      f.seek(f.position() + size + (size & 1));  // skip, chunks are word-aligned
    }
  }
  return false;
}

// Put one sample in the ring, sleeping while it's full.
static void push(uint8_t v) {
  while (head - tail >= RING) vTaskDelay(1);
  ring[head % RING] = v;
  head = head + 1;
}

static void playFile(const char* path, float volume) {
  File f = LittleFS.open(path, "r");
  if (!f) {
    Serial.printf("audio: %s not found\n", path);
    return;
  }
  WavInfo w;
  if (!readHeader(f, w) || w.channels != 1 || (w.bits != 8 && w.bits != 16)) {
    Serial.printf("audio: %s must be mono 8- or 16-bit PCM WAV\n", path);
    f.close();
    return;
  }
  const int bytesPerSample = w.bits / 8;
  const float expected = w.dataBytes / (float)(w.sampleRate * bytesPerSample);
  Serial.printf("audio: %s, %lu Hz, %u-bit, %.1f s\n", path, (unsigned long)w.sampleRate, w.bits, expected);

  head = tail = 0;
  timerAlarmWrite(timer, 40000000UL / w.sampleRate, true);  // one interrupt per sample
  timerAlarmEnable(timer);
  digitalWrite(PIN_AMP_EN, LOW);
  for (uint32_t i = 0; i < w.sampleRate / 50; i++) push(128);  // ~20 ms of silence: no pop

  const uint32_t startedMs = millis();
  uint8_t in[256];
  uint32_t remaining = w.dataBytes;
  while (remaining > 0 && !stopRequested) {
    int n = f.read(in, min<uint32_t>(sizeof in, remaining));
    if (n <= 0) break;
    remaining -= n;
    for (int i = 0; i + bytesPerSample <= n; i += bytesPerSample) {
      int s = bytesPerSample == 1 ? in[i] - 128                             // 8-bit: unsigned
                                  : (int16_t)(in[i] | in[i + 1] << 8) >> 8;  // 16-bit: signed
      push((uint8_t)constrain(128 + (int)(s * volume), 0, 255));
    }
  }
  f.close();
  if (stopRequested) head = tail;          // drop what's queued
  while (tail != head) vTaskDelay(1);      // let the queued samples play out
  // Timing check: real playback time vs the clip's length.
  Serial.printf("audio: played %.2f s of audio in %.2f s\n", expected, (millis() - startedMs) / 1000.0f);

  delay(20);
  timerAlarmDisable(timer);
  dacOut(128);
  digitalWrite(PIN_AMP_EN, HIGH);
}

static void audioTask(void*) {
  playFile(pendingPath, pendingVolume);
  playing = false;
  task = nullptr;
  vTaskDelete(nullptr);
}

bool start(const char* path, float volume) {
  if (playing) stop();
  if (!LittleFS.exists(path)) {
    Serial.printf("audio: %s not found\n", path);
    return false;
  }
  strlcpy(pendingPath, path, sizeof pendingPath);
  pendingVolume = volume;
  stopRequested = false;
  playing = true;
  // Core 0, priority 2: alongside Wi-Fi, away from loop() on core 1.
  if (xTaskCreatePinnedToCore(audioTask, "audio", 8192, nullptr, 2, &task, 0) != pdPASS) {
    playing = false;
    return false;
  }
  return true;
}

bool busy() { return playing; }

void stop() {
  if (!playing) return;
  stopRequested = true;
  while (playing) delay(5);
}

bool play(const char* path, float volume) {
  if (!start(path, volume)) return false;
  while (playing) delay(10);
  return true;
}

}  // namespace audio
