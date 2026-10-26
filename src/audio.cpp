#include "audio.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <driver/i2s.h>

#include "config.h"

// Playback goes through the I2S peripheral in "built-in DAC" mode: the chip's
// DMA streams samples from a buffer to the DAC on IO26 at the right rate by
// itself. A small background task (on core 0, away from loop() on core 1)
// reads the file and keeps that buffer topped up, sleeping while it's full.
// So the screen can animate while a clip plays.
//
// (The first version timed every sample with a busy loop on the main core,
// which froze everything else for the length of the clip.)

namespace audio {

constexpr i2s_port_t PORT = I2S_NUM_0;

static TaskHandle_t task = nullptr;
static volatile bool playing = false;
static volatile bool stopRequested = false;
static char pendingPath[48];
static float pendingVolume = 1.0f;

bool begin() {
  pinMode(PIN_AMP_EN, OUTPUT);
  digitalWrite(PIN_AMP_EN, HIGH);  // amp off until something plays
  // Uses the partition labeled "spiffs" in the default partition table.
  if (!LittleFS.begin(false)) {
    Serial.println("audio: LittleFS mount failed (run: pio run -t uploadfs)");
    return false;
  }

  i2s_config_t cfg = {};
  cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_DAC_BUILT_IN);
  cfg.sample_rate = 16000;  // reset per clip
  cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;  // the DAC uses the top 8 bits
  cfg.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;  // stereo frames; same sample in both
  cfg.communication_format = I2S_COMM_FORMAT_STAND_MSB;
  cfg.dma_buf_count = 8;
  cfg.dma_buf_len = 256;  // 8 x 256 frames = 128 ms of buffer at 16 kHz
  cfg.use_apll = false;
  if (i2s_driver_install(PORT, &cfg, 0, nullptr) != ESP_OK) {
    Serial.println("audio: I2S driver install failed");
    return false;
  }
  i2s_set_pin(PORT, nullptr);                // nullptr = built-in DAC pins
  i2s_set_dac_mode(I2S_DAC_CHANNEL_LEFT_EN);  // DAC channel 2 = IO26 only
  i2s_zero_dma_buffer(PORT);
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

// Writes `frames` frames of silence (the DAC midpoint) to settle the output.
static void writeSilence(int frames) {
  static const uint16_t mid[2] = {0x8000, 0x8000};
  size_t written;
  for (int i = 0; i < frames; i++) i2s_write(PORT, mid, sizeof mid, &written, portMAX_DELAY);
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
  Serial.printf("audio: %s, %lu Hz, %u-bit, %.1f s\n", path, (unsigned long)w.sampleRate,
                w.bits, w.dataBytes / (float)(w.sampleRate * (w.bits / 8)));

  i2s_set_sample_rates(PORT, w.sampleRate);
  digitalWrite(PIN_AMP_EN, LOW);
  writeSilence(w.sampleRate / 50);  // ~20 ms at the midpoint: no pop when the amp wakes

  const int bytesPerSample = w.bits / 8;
  // One byte in can be one sample (8-bit), so `out` needs a stereo frame
  // (two 16-bit values) for every input byte. Undersizing it overran the
  // task's stack and corrupted the heap (found 2026-10-25).
  uint8_t in[256];
  uint16_t out[2 * sizeof in];
  uint32_t remaining = w.dataBytes;
  while (remaining > 0 && !stopRequested) {
    int n = f.read(in, min<uint32_t>(sizeof in, remaining));
    if (n <= 0) break;
    remaining -= n;
    int frames = 0;
    for (int i = 0; i + bytesPerSample <= n; i += bytesPerSample) {
      int s = bytesPerSample == 1 ? in[i] - 128                             // 8-bit: unsigned
                                  : (int16_t)(in[i] | in[i + 1] << 8) >> 8;  // 16-bit: signed
      uint16_t v = (uint16_t)constrain(128 + (int)(s * volume), 0, 255) << 8;
      out[2 * frames] = v;
      out[2 * frames + 1] = v;
      frames++;
    }
    size_t written;
    // Blocks (sleeping, not spinning) until the DMA has room.
    i2s_write(PORT, out, frames * 2 * sizeof(uint16_t), &written, portMAX_DELAY);
  }
  f.close();

  writeSilence(w.sampleRate / 10);  // let the last real samples play out, then settle
  i2s_zero_dma_buffer(PORT);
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
