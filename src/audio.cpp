#include "audio.h"

#include <Arduino.h>
#include <LittleFS.h>

#include "config.h"

namespace audio {

constexpr int PIN_DAC = 26;

bool begin() {
  pinMode(PIN_AMP_EN, OUTPUT);
  digitalWrite(PIN_AMP_EN, HIGH);  // amp off until something plays
  // Uses the partition labeled "spiffs" in the default partition table.
  if (!LittleFS.begin(false)) {
    Serial.println("audio: LittleFS mount failed (run: pio run -t uploadfs)");
    return false;
  }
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

bool play(const char* path, float volume) {
  File f = LittleFS.open(path, "r");
  if (!f) {
    Serial.printf("audio: %s not found\n", path);
    return false;
  }
  WavInfo w;
  if (!readHeader(f, w) || w.channels != 1 || (w.bits != 8 && w.bits != 16)) {
    Serial.printf("audio: %s must be mono 8- or 16-bit PCM WAV\n", path);
    f.close();
    return false;
  }
  Serial.printf("audio: %s, %lu Hz, %u-bit, %.1f s\n", path, (unsigned long)w.sampleRate,
                w.bits, w.dataBytes / (float)(w.sampleRate * (w.bits / 8)));

  const uint32_t period_us = 1000000 / w.sampleRate;
  const int bytesPerSample = w.bits / 8;
  uint8_t buf[512];
  uint32_t remaining = w.dataBytes;

  digitalWrite(PIN_AMP_EN, LOW);
  dacWrite(PIN_DAC, 128);
  delay(20);  // let the amp settle so the clip doesn't start with a pop

  uint32_t next = micros();
  while (remaining > 0) {
    int n = f.read(buf, min<uint32_t>(sizeof buf, remaining));
    if (n <= 0) break;
    remaining -= n;
    for (int i = 0; i + bytesPerSample <= n; i += bytesPerSample) {
      int s = bytesPerSample == 1 ? buf[i] - 128                         // 8-bit: unsigned
                                  : (int16_t)(buf[i] | buf[i + 1] << 8) >> 8;  // 16-bit: signed
      dacWrite(PIN_DAC, (uint8_t)constrain(128 + (int)(s * volume), 0, 255));
      next += period_us;
      while ((int32_t)(micros() - next) < 0) {
      }
    }
  }

  dacWrite(PIN_DAC, 128);
  delay(20);
  digitalWrite(PIN_AMP_EN, HIGH);
  f.close();
  return true;
}

}  // namespace audio
