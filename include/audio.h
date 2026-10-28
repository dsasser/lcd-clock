#pragma once
// WAV playback from the ESP32's flash (LittleFS) through the DAC (IO26) and
// the onboard amp (enable IO4, LOW = on). A timer interrupt paces the samples,
// so drawing can carry on while a clip plays (see audio.cpp).
//
// Clips live in the project's data/ folder and are uploaded with
//   pio run -t uploadfs
// Best format: mono, 8-bit unsigned PCM, 16 kHz (tools/convert-clip.sh makes it).
// The DAC is 8-bit, so 8-bit files lose nothing and take half the space.
// 16-bit mono files also play; they're converted on the fly.

#include <stdint.h>

namespace audio {

// Mount the filesystem and set up I2S. Call once in setup().
bool begin();

// Start a clip in the background and return at once, e.g. start("/test.wav").
// volume: 0.0 to 1.0, scales the sample around the DAC midpoint.
// Returns false if the file is missing. Starting a new clip stops the old one.
bool start(const char* path, float volume = 1.0f);

bool busy();  // true while a clip is playing
void stop();  // stop early (waits for the background task to finish)

// Play a clip and wait for it to finish.
bool play(const char* path, float volume = 1.0f);

}  // namespace audio
