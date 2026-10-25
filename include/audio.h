#pragma once
// WAV playback from the ESP32's flash (LittleFS) through the DAC (IO26) and
// the onboard amp (enable IO4, LOW = on).
//
// Clips live in the project's data/ folder and are uploaded with
//   pio run -t uploadfs
// Best format: mono, 8-bit unsigned PCM, 16 kHz (tools/convert-clip.sh makes it).
// The DAC is 8-bit, so 8-bit files lose nothing and take half the space.
// 16-bit mono files also play; they're converted on the fly.

#include <stdint.h>

namespace audio {

// Mount the filesystem. Call once in setup(). Returns false if it failed.
bool begin();

// Play a clip, e.g. play("/test.wav"). Blocks until the clip ends.
// volume: 0.0 to 1.0, scales the sample around the DAC midpoint.
// Returns false if the file is missing or not a format we can play.
bool play(const char* path, float volume = 1.0f);

}  // namespace audio
