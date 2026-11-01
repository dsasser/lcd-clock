#pragma once
// Tap for a joke: plays a random clip from /jokes/ on the clip partition
// (data/jokes/ in the project). Add or remove recordings, then upload:
//   pio run -e e32r40t-ota -t uploadfs
// Never the same joke twice in a row.
//
// Plus today's AI joke from kismet (GET /v1/clock/joke), kept as /daily.wav.
// The first tap after a new one arrives plays it; after that it's one more
// joke in the mix. When kismet has none (404), the clock deletes its copy, so
// removing the file on kismet turns the feature off.

namespace jokes {

void begin();       // list /jokes/*.wav (call after audio::begin)
bool play(float volume);  // start a joke; false if there are none
int count();        // recorded jokes, not counting today's

// Call from loop() once the time is valid. Checks kismet for a new joke every
// minute (an unchanged one costs a bodyless 304), so the settings page's
// "New joke" shows up quickly. Downloading blocks for about a second; skipped
// while a clip is playing.
void poll();

}  // namespace jokes
