#pragma once
// The birthday reveal: block confetti rains and piles up, a Minecraft-style
// dialog says HAPPY BIRTHDAY, and the level gag runs (LEVEL 8... 99?! ...nope,
// LEVEL 9!) while Dad's recorded message plays. Ends on "swipe to replay, tap
// for the clock".
//
// When it plays:
//   - the first power-on (a flag in flash remembers it played)
//   - the first morning screen (OK to get up, or day) each birthday
//   - any time, hidden: 5 quick taps in the top-left corner (main.cpp)
// Rehearsal: hold BOOT for 3 s to arm it for the next power-on.

#include "face.h"

namespace reveal {

void begin();  // load the "already played" flags from flash

// Should it play by itself right now? (first power-on, or the birthday morning)
bool due(const FaceState& now);

// Runs the whole sequence; returns when he taps through to the clock (or after
// a couple of minutes untouched). Marks it played. The caller redraws the face.
void play(LGFX& lcd, const FaceState& now);

// Rehearsal: clear the flags so the NEXT power-on plays it (not this one).
void armForNextBoot();

// The page's "Play it now" / "Arm for next power-on" buttons, as counters in
// settings::reveal. Arms by itself; returns true when it should play now. Each
// press is handled once: the last counter values seen are kept in flash.
bool remoteRequest();

}  // namespace reveal
