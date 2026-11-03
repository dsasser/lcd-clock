#pragma once
// Settings from kismet, plus the clock's heartbeat back to it.
//
// kismet is the source of truth (http://192.168.1.115/clock/ edits them). Every
// minute the clock asks GET /v1/clock/config with If-None-Match: "<version>";
// an unchanged config costs a bodyless 304. New settings are applied to
// `schedule` and the brightness levels, and the JSON is cached in flash (NVS),
// so after a reboot the clock uses its last settings even if kismet is down.
// With nothing cached, the built-in defaults (schedule.cpp, config.h) apply.

#include <stdint.h>
#include <time.h>

#include "schedule.h"

struct Brightness {
  uint8_t day, windDown, bedtime, stayInBed, okToGetUp, tap;
};

// "Hold this mode until a time", from the page's quick buttons.
struct Force {
  bool active;
  Mode mode;
  time_t until;  // UTC seconds
};

// Birthday reveal controls from the page. play/arm are counters: the clock acts
// once each time one moves past the last value it handled (reveal.cpp).
struct RevealSettings {
  bool enabled;  // automatic plays (first power-on, each birthday)
  uint32_t play, arm;
};

// Motion sensor (motion.h). Off by default, so a missing or noisy sensor can't
// darken the screen until it's been checked.
struct MotionSettings {
  bool enabled;
  uint8_t idleMin;    // Day screen: minutes with no motion or touch before dimming
  uint8_t idleLevel;  // backlight while idle, 0 = off
  bool morning;       // greet the first motion on the Good morning screen
};

// The clock faces, by the names the API uses ("block", "ink", ...).
enum class ThemeId : uint8_t { Block, Ink, Friendly, Space };
constexpr int THEME_COUNT = 4;

namespace settings {

extern Brightness brightness;
extern RevealSettings reveal;
extern MotionSettings motion;
extern uint8_t volume;  // 1-100, for jokes and the reveal message
extern ThemeId theme;
extern Force force;
extern uint32_t version;  // settings version last applied (0 = built-in defaults)

void begin();  // load the cached copy from flash, if any

// Call from loop(). About once a minute (and soon after Wi-Fi connects) it
// fetches settings and sends a heartbeat. Blocks for up to a few seconds when
// kismet is slow, so loop() should tolerate a short pause.
void poll(Mode mode, const char* timeSource, bool rtcOk);

const char* modeKey(Mode m);  // "bedtime", etc.: the names the API uses
const char* themeKey(ThemeId t);  // "block", "ink", "friendly", "space"

uint8_t& levelFor(Mode m);  // that mode's brightness, in `brightness`

// A change made on the clock's own settings screen. Applied and saved in flash
// at once, then sent to kismet (PUT /v1/clock/config, like the page) so both
// agree. If kismet can't be reached, poll() sends it later. Returns true if
// kismet has it already.
bool change(Mode m, uint8_t level, uint8_t newVolume, ThemeId newTheme);

}  // namespace settings
