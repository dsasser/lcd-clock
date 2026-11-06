#pragma once
#include <stdint.h>

// ---- Board pins (E32R40T spec, section 4.2). Display/touch pins are in display.h.
constexpr int PIN_AMP_EN  = 4;    // audio amp enable, LOW = on. Keep HIGH when silent (hiss)
constexpr int PIN_LED_R   = 22;   // onboard RGB LED, common anode, LOW = on
constexpr int PIN_LED_G   = 16;
constexpr int PIN_LED_B   = 17;
// DS3231 RTC on the I2C header. The spec says SDA IO32 / SCL IO25, but the
// RTC cable crosses them (found with the i2c-scan target, 2026-10-25). The
// ESP32 can put I2C on any pins, so the swap lives here, not in the cable.
constexpr int PIN_I2C_SDA = 25;
constexpr int PIN_I2C_SCL = 32;
constexpr int PIN_PIR     = 35;   // AM312 motion sensor OUT (input-only pin; HIGH = motion)

// ---- Time
// kismet's chrony. The clock never talks to the internet.
#define NTP_SERVER "192.168.1.115"
// kismet's gateway: settings (/v1/clock/config) and the heartbeat.
#define GATEWAY_URL "http://192.168.1.115"
// Shown on the settings page, so you can tell which build is running.
#define FW_VERSION "block-" __DATE__ " " __TIME__
// US Pacific with DST rules. The RTC stores UTC; this string makes it local.
#define TZ_POSIX "PST8PDT,M3.2.0,M11.1.0"
constexpr bool CLOCK_24H = false;

// ---- Display
constexpr uint8_t BRIGHTNESS = 200;      // 0-255 backlight PWM, at boot
// Landscape: 1 or 3 (180 degrees apart). 3 since the fixed carrier orientation
// (2026-11-03). Touch follows it: the calibration below is in the panel's own
// coordinates, and LovyanGFX applies the rotation after it.
constexpr uint8_t ROTATION = 3;
constexpr bool SHOW_COLOR_TEST = false;  // bring-up: R/G/B bars for 2 s at boot (colors verified 2026-10-21)

// Backlight per mode, 0-255. These are the defaults; the settings page on
// kismet overrides them (settings::brightness). Night values are a first guess: check them in a
// dark room, since LCD blacks glow at low backlight. The night colors are
// bright (readable at an angle), so the backlight carries the dimming.
constexpr uint8_t BRIGHT_DAY = 200;
constexpr uint8_t BRIGHT_WIND_DOWN = 60;
constexpr uint8_t BRIGHT_BEDTIME = 10;
constexpr uint8_t BRIGHT_STAY_IN_BED = 14;
constexpr uint8_t BRIGHT_OK_TO_GET_UP = 180;

// At night, a tap brightens the screen to BRIGHT_TAP for TAP_BOOST_MS, then it
// drops back to the mode's level.
constexpr uint8_t BRIGHT_TAP = 90;
constexpr uint32_t TAP_BOOST_MS = 15000;

// ---- Motion sensor (motion.h). Off until the settings page turns it on.
// Day screen: after the idle minutes with no motion or touch, the backlight
// drops to the idle level (0 = off). Motion or a tap wakes it.
// Good morning screen: the first motion of the morning swaps "Good morning!"
// for MORNING_GREETING for MORNING_GREETING_MS. Night is left alone.
constexpr uint32_t MOTION_WARMUP_MS = 60000;  // AM312 settling time after power-on
constexpr uint8_t MOTION_IDLE_MIN = 10;       // defaults until the page says otherwise
constexpr uint8_t MOTION_IDLE_LEVEL = 0;
#define MORNING_GREETING "Hey Logan!"         // fits where "Good morning!" goes
constexpr uint32_t MORNING_GREETING_MS = 60000;

// ---- Birthday reveal (reveal.cpp)
#define BIRTHDAY_NAME "LOGAN"
constexpr int BIRTH_YEAR = 2017;  // age (his "level") = this year - BIRTH_YEAR
constexpr int BIRTH_MONTH = 11, BIRTH_DAY = 7;
// The message clip; falls back to /test.wav until the real one is uploaded.
#define REVEAL_CLIP "/birthday.wav"

// ---- Touch
// From the touch-cal target (2026-10-25). Holds for either landscape rotation (see ROTATION).
// Re-run it if touches land off target: pio run -e touch-cal -t upload
// Touches right at the border can read a few pixels past the edge; clamp them.
constexpr uint16_t TOUCH_CAL[8] = {552, 3777, 402, 331, 3566, 3754, 3576, 346};
