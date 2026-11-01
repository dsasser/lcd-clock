#pragma once
// On-screen settings. A small gear in the bottom-right corner of every screen
// opens them: brightness for the current mode, volume, theme, restart. Changes go to
// kismet like the settings page's (settings::change), so the two stay in step.
// Closes on Done, or by itself after 30 s untouched.

#include <stdint.h>

#include "display.h"
#include "schedule.h"

namespace menu {

bool gearHit(int32_t x, int32_t y);   // is this touch on the gear?
void drawGear(LGFX& lcd, uint16_t color);  // draw it (the face may have painted over it)
void open(LGFX& lcd, Mode mode);      // takes over the screen until closed

}  // namespace menu
