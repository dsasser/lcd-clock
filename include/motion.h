#pragma once
// AM312 motion sensor (PIR) on IO35. IO35 is input-only with no pull-up, which
// is fine: the AM312 drives its output both high and low. OUT goes HIGH for
// about 2 s when something warm moves, and longer while it keeps moving.
//
// The sensor settles for about a minute after power-on and can fire on its own
// while it does, so edges before MOTION_WARMUP_MS are ignored.
//
// Watch for false triggers from the Wi-Fi radio (a known AM312 + ESP32 issue):
// every edge is logged to serial, and the count goes out with the heartbeat.

#include <stdint.h>

namespace motion {

void begin();               // call once in setup()
bool poll();                // call every loop() pass; true on a new motion edge
uint32_t events();          // edges since boot, not counting the warm-up
int32_t secondsSince();     // since the last edge, or -1 if none yet

}  // namespace motion
