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

// ---- Time
// kismet's chrony. The clock never talks to the internet.
#define NTP_SERVER "192.168.1.115"
// US Pacific with DST rules. The RTC stores UTC; this string makes it local.
#define TZ_POSIX "PST8PDT,M3.2.0,M11.1.0"
constexpr bool CLOCK_24H = false;

// ---- Display
constexpr uint8_t BRIGHTNESS = 200;      // 0-255 backlight PWM
constexpr bool SHOW_COLOR_TEST = true;   // bring-up: R/G/B bars for 2 s at boot

// ---- Touch
// From the touch-cal target (2026-10-25), done in rotation 1 (landscape).
// Re-run it if touches land off target: pio run -e touch-cal -t upload
// Touches right at the border can read a few pixels past the edge; clamp them.
constexpr uint16_t TOUCH_CAL[8] = {552, 3777, 402, 331, 3566, 3754, 3576, 346};
