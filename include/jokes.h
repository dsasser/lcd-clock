#pragma once
// Tap for a joke: plays a random clip from /jokes/ on the clip partition
// (data/jokes/ in the project). Add or remove recordings, then upload:
//   pio run -e e32r40t-ota -t uploadfs
// Never the same joke twice in a row.

namespace jokes {

void begin();       // list /jokes/*.wav (call after audio::begin)
bool play(float volume);  // start a random joke; false if there are none
int count();

}  // namespace jokes
