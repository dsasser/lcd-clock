#pragma once
// A clock face ("theme") draws the clock's state; it doesn't decide anything.
// main.cpp works out the time, mode and progress, fills a FaceState, and hands
// it over. Adding a theme later means one new file with a draw() function.

#include <time.h>

#include "display.h"
#include "schedule.h"
#include "weather.h"

struct FaceState {
  bool timeValid;   // false until the RTC or NTP has set the clock
  tm local;         // local time, already split into hour, minute, weekday
  ModeInfo mode;    // from modeAt()
  bool talking;     // a joke is playing: show the speech bubble
  Weather wx;       // from kismet; wx.valid is false when there's nothing to show
  char banner[28];  // Day screen: a countdown or "Happy Halloween!" in place of
                    // the weekday, or "" (special.h). Good morning screen: the
                    // motion greeting in place of "Good morning!", or ""
};

class Theme {
 public:
  virtual ~Theme() = default;
  // prev is the state last drawn, or nullptr for "draw everything". Themes use
  // it to redraw only what changed: the panel holds the old pixels, and
  // repainting the whole screen every minute would flash.
  virtual void draw(LGFX& lcd, const FaceState& now, const FaceState* prev) = 0;
  // The settings gear's color on this face, so it shows without shouting.
  virtual uint16_t gearColor(Mode m) const { return 0x8410; }
};

Theme& blockTheme();     // Block world (Minecraft-style), the Nov 7 face
Theme& inkTheme();       // Night ink: brush digits, checker strip, wisteria
Theme& friendlyTheme();  // Big and friendly: round digits, warm colors
Theme& spaceTheme();     // Space: stars, a planet, a rocket for the wake-up bar
