// LCD clock skeleton: big time, date, day of week.
//
// Time sources, in order of trust:
//   1. NTP from kismet (192.168.1.115). Each sync is written back to the RTC.
//   2. DS3231 RTC (stores UTC). Sets the clock at boot, before Wi-Fi is up.
//   3. Nothing: show "--:--" rather than a wrong time.
//
// ---- Display primer (read once, then the comments below will make sense) ----
//
// * The screen is a grid of pixels with (0,0) at the TOP-LEFT corner. x grows
//   to the right, y grows DOWN (not up, like a math graph). In landscape this
//   panel is 480 wide by 320 tall, so the bottom-right pixel is (479,319).
//
// * The ST7796 panel has its own memory holding every pixel. The ESP32 sends it
//   pixels over SPI (a fast serial bus), and the panel keeps showing them until
//   told otherwise. There are no layers and no "undo": to erase something you
//   draw over it, usually with a background-colored rectangle.
//
// * Sending pixels takes real time. A full 480x320 screen at 16 bits per pixel
//   is about 300 KB; at 40 MHz SPI that is roughly 60 ms. That is why this code
//   only redraws when something changed, and only the parts that changed.
//
// * Flicker comes from the viewer seeing a half-finished frame: "erase to
//   black, then draw the digits" shows a black flash in between. A sprite fixes
//   that (see timeSprite below).
//
// * Colors are 16-bit "RGB565": 5 bits red, 6 bits green, 5 bits blue packed
//   into one number. TFT_BLACK, TFT_WHITE, etc. are ready-made constants.
//
// * The library here is LovyanGFX. The LGFX class (display.h) tells it which
//   panel chip, which pins, and how fast the bus runs; main.cpp just draws.

#include <Arduino.h>
#include <RTClib.h>      // DS3231 real-time clock driver
#include <WiFi.h>
#include <Wire.h>        // I2C bus, which the RTC talks over
#include <esp_sntp.h>    // ESP-IDF's NTP client (runs in the background)
#include <sys/time.h>    // settimeofday(): set the ESP32's system clock
#include <time.h>        // time(), localtime_r(), strftime()

#include "config.h"
#include "display.h"
#include "secrets.h"

// The display object. All drawing calls straight to `lcd` go to the panel
// over SPI immediately, so the viewer can watch them happen.
static LGFX lcd;

// A sprite is an off-screen image in the ESP32's RAM (a "framebuffer"). You
// draw into it with the same calls as `lcd` (fillScreen, drawString, ...), but
// nothing reaches the panel until pushSprite() copies the finished image over
// in one go. The viewer never sees the erase step, so no flicker.
// `&lcd` tells the sprite which display it will eventually be pushed to.
static LGFX_Sprite timeSprite(&lcd);  // drawn off-screen, then pushed: no flicker
static RTC_DS3231 rtc;

static bool rtcPresent = false;
static bool timeValid = false;
static const char* timeSource = "none";
// `volatile` because onNtpSync() runs in a different FreeRTOS task than
// loop(). It tells the compiler "re-read this from memory every time", so
// loop() actually sees the change instead of a cached copy.
static volatile bool ntpJustSynced = false;  // set by the SNTP task, handled in loop()

// Screen layout, in pixels. Picture three horizontal bands:
//   y = 0 .. 59      top band: AM/PM
//   y = 60 .. 189    time band: the big digits (this is the sprite's area)
//   y = 190 .. 319   bottom band: day, date, status line
constexpr int W = 480, H = 320;  // landscape
constexpr int TIME_Y = 60, TIME_H = 130;
// 0x7BEF in RGB565 is red 15/31, green 31/63, blue 15/31: about half of each,
// which is a mid grey.
// uint16_t, not uint32_t: LovyanGFX reads a color's C++ type as its format.
// uint16_t = RGB565, uint32_t = RGB888. As uint32_t, TFT_RED (0xF800) became
// RGB888 0x00F800, which is green.
constexpr uint16_t BG = TFT_BLACK, FG = TFT_WHITE, DIM = 0x7BEF;  // 0x7BEF = mid grey

// Called by the SNTP task when a sync lands. Keep it tiny: just raise a flag.
// Drawing or touching the RTC here could collide with loop() doing the same.
static void onNtpSync(struct timeval*) { ntpJustSynced = true; }

// Bring-up check: three full-height bars, red / green / blue, left to right.
// If the colors come out wrong, check the color constants are uint16_t first
// (see BG above), then the panel settings in display.h.
static void colorTest() {
  const struct { uint16_t c; const char* name; } bars[] = {  // uint16_t = RGB565, see BG above
      {TFT_RED, "RED"}, {TFT_GREEN, "GREEN"}, {TFT_BLUE, "BLUE"}};
  // FreeSansBold18pt7b: the FreeSans Bold typeface at 18 point. "7b" means it
  // only contains 7-bit ASCII characters (no accents), which keeps it small.
  lcd.setFont(&fonts::FreeSansBold18pt7b);
  // The "datum" is which point of the text the (x, y) you pass refers to.
  // Default is top_left. middle_center means (x, y) is the text's center,
  // which makes centering text a one-liner.
  lcd.setTextDatum(middle_center);
  for (int i = 0; i < 3; i++) {
    // fillRect(x, y, width, height, color): a solid rectangle.
    lcd.fillRect(i * W / 3, 0, W / 3, H, bars[i].c);
    // Text color with a second (background) color: each glyph's box is painted
    // in that color too. With one argument, only the letter strokes are drawn
    // and whatever was underneath shows through ("transparent" text).
    lcd.setTextColor(TFT_WHITE, bars[i].c);
    lcd.drawString(bars[i].name, i * W / 3 + W / 6, H / 2);  // center of each bar
  }
  delay(2000);
}

// Boot: trust the RTC only if it kept running (battery present, never lost power).
static void loadTimeFromRtc() {
  // I2C is a two-wire bus (data + clock). Wire.begin picks which GPIOs carry it.
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  rtcPresent = rtc.begin(&Wire);  // false if nothing answers at the DS3231's address
  if (!rtcPresent) {
    Serial.println("RTC: not found");
    return;
  }
  // The DS3231 sets a flag if its oscillator ever stopped (no coin cell, or
  // the cell died). Its time is garbage in that case, so don't use it.
  if (rtc.lostPower()) {
    Serial.println("RTC: lost power, waiting for NTP");
    return;
  }
  // Copy RTC time (seconds since 1970, UTC) into the ESP32's own system clock.
  // From here on, time() works and keeps ticking on the ESP32's crystal; the
  // RTC isn't read again until the next boot.
  struct timeval tv = {(time_t)rtc.now().unixtime(), 0};
  settimeofday(&tv, nullptr);
  timeValid = true;
  timeSource = "RTC";
  Serial.println("RTC: clock set from RTC");
}

static void startNetworkTime() {
  WiFi.mode(WIFI_STA);  // station = a normal client joining a network (not an access point)
  WiFi.setHostname("lcd-clock");
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);  // non-blocking; the clock runs meanwhile

  sntp_set_time_sync_notification_cb(onNtpSync);
  // Starts the background NTP client and sets the TZ rule. The system clock
  // always holds UTC; TZ is only applied when converting with localtime_r().
  configTzTime(TZ_POSIX, NTP_SERVER);  // also sets TZ for localtime_r
}

// Draws the big HH:MM into the sprite, then pushes the sprite to the time band.
static void drawTime(const tm* t) {
  char hhmm[6] = "--:--";  // 5 characters + the '\0' terminator
  if (timeValid) {
    int hour = t->tm_hour;
    if (!CLOCK_24H) hour = hour % 12 == 0 ? 12 : hour % 12;
    snprintf(hhmm, sizeof hhmm, "%d:%02d", hour, t->tm_min);
  }
  // Everything below happens in RAM. The panel still shows the old time.
  // Note the coordinates are the SPRITE's own: (0,0) is the sprite's top-left,
  // not the screen's.
  timeSprite.fillScreen(BG);  // erase the whole sprite (not the screen)
  // Font7 is a built-in font that only has digits and ':' drawn like a
  // 7-segment display. Native height is 48 px; setTextSize(2) doubles it.
  // Scaling a bitmap font makes it blockier; fine for 7-segment shapes.
  timeSprite.setFont(&fonts::Font7);  // 7-segment digits, scaled 2x = ~96 px tall
  timeSprite.setTextSize(2);
  timeSprite.setTextColor(FG);
  timeSprite.setTextDatum(middle_center);
  timeSprite.drawString(hhmm, W / 2, TIME_H / 2);  // center of the sprite
  // Now copy the finished image to the screen with its top-left at (0, TIME_Y).
  // The old digits are replaced in one pass, so there's no visible blank frame.
  timeSprite.pushSprite(0, TIME_Y);
}

// The smaller text above and below the time band. Drawn straight to the panel
// (no sprite): it changes once a minute and a brief flash there is barely
// noticeable, and another full-width sprite would cost RAM we don't have.
static void drawDateAndStatus(const tm* t) {
  // Erase the bottom band and the top band by painting them background color.
  // Without this, new text would draw on top of the old text.
  lcd.fillRect(0, TIME_Y + TIME_H, W, H - TIME_Y - TIME_H, BG);
  lcd.fillRect(0, 0, W, TIME_Y, BG);
  lcd.setTextDatum(middle_center);

  if (timeValid) {
    char line[40];
    strftime(line, sizeof line, "%A", t);  // full weekday name, e.g. "Tuesday"
    lcd.setFont(&fonts::FreeSansBold18pt7b);
    lcd.setTextColor(FG);  // one color = transparent background; the fillRect above did the erasing
    lcd.drawString(line, W / 2, TIME_Y + TIME_H + 30);  // 30 px below the time band
    // "%-d" (day without a leading zero) is a glibc extension the ESP32's newlib
    // doesn't support; it printed "October y". Build the day number by hand.
    char month[12];
    strftime(month, sizeof month, "%B", t);
    snprintf(line, sizeof line, "%s %d, %d", month, t->tm_mday, t->tm_year + 1900);  // e.g. "October 21, 2026"
    lcd.setFont(&fonts::FreeSans12pt7b);
    lcd.drawString(line, W / 2, TIME_Y + TIME_H + 72);
    if (!CLOCK_24H) {
      lcd.setFont(&fonts::FreeSansBold12pt7b);
      lcd.drawString(t->tm_hour < 12 ? "AM" : "PM", W / 2, TIME_Y - 16);  // just above the digits
    }
  }

  // Bring-up status line. Remove once the clock face is designed.
  char status[64];
  snprintf(status, sizeof status, "WiFi %s  |  time %s  |  RTC %s",
           WiFi.isConnected() ? "ok" : "--", timeSource, rtcPresent ? "ok" : "missing");
  lcd.setFont(&fonts::Font2);  // small built-in font, 16 px tall
  lcd.setTextColor(DIM);
  lcd.drawString(status, W / 2, H - 12);  // centered 12 px above the bottom edge
}

void setup() {
  // The amp and RGB LED are "active low": the pin going LOW turns them ON.
  // Drive them HIGH first thing so they don't hiss or glow during boot.
  pinMode(PIN_AMP_EN, OUTPUT);
  digitalWrite(PIN_AMP_EN, HIGH);  // amp off
  for (int pin : {PIN_LED_R, PIN_LED_G, PIN_LED_B}) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);  // LED off
  }
  Serial.begin(115200);

  // init() sends the panel its startup command sequence (wake up, pixel
  // format, etc.). The screen shows random noise until something is drawn.
  lcd.init();
  // The panel is natively portrait (320x480). Rotation 0-3 turns the
  // coordinate system in 90 degree steps; 1 and 3 are the two landscapes.
  // After this, W=480 and H=320 match what lcd draws to.
  lcd.setRotation(1);  // landscape. Try 3 if it's upside down in the stand
  // The pixels don't make light; an LED backlight behind them does. Brightness
  // is set by PWM: switching the backlight on and off very fast, where 0-255
  // is the fraction of time it's on.
  lcd.setBrightness(BRIGHTNESS);
  // Map the touch panel's raw readings to screen pixels. The values came from
  // tapping four corner markers once (touch-cal target), in this same rotation.
  lcd.setTouchCalibrate(const_cast<uint16_t*>(TOUCH_CAL));
  if (SHOW_COLOR_TEST) colorTest();
  lcd.fillScreen(BG);

  // Sprite memory = width x height x bytes per pixel. At 8 bits per pixel
  // (256 colors, RGB332) that's 480 x 130 x 1 = 62,400 bytes. At 16 bits it
  // would be 125 KB, and the Wi-Fi stack needs a lot of the ESP32's ~300 KB.
  // pushSprite converts to the panel's 16-bit format on the way out. Black and
  // white survive 8-bit exactly; subtle colors would get rounded.
  timeSprite.setColorDepth(8);  // 480x130 at 8 bit = 62 KB; 16 bit would crowd Wi-Fi
  timeSprite.createSprite(W, TIME_H);  // allocates the RAM; must come after setColorDepth

  loadTimeFromRtc();
  startNetworkTime();
}

void loop() {
  // `static` locals keep their value between loop() calls (they're set up
  // once, not on every call).
  static int lastMinute = -1;  // -1 never matches a real minute, so the first pass always draws
  static String lastState;

  // Handle the flag the SNTP task raised. Doing the work here, in loop(),
  // keeps all I2C and drawing on one task.
  if (ntpJustSynced) {
    ntpJustSynced = false;
    timeValid = true;
    timeSource = "NTP";
    if (rtcPresent) rtc.adjust(DateTime((uint32_t)time(nullptr)));  // save fresh UTC to the RTC
    Serial.println("NTP: synced from " NTP_SERVER);
  }

  // time() = UTC seconds since 1970. localtime_r() applies the TZ rule
  // (including DST) and splits it into hour, minute, weekday, etc.
  time_t now = time(nullptr);
  tm local;
  localtime_r(&now, &local);

  // Redraw only when the minute ticks over or a status value changes. Most
  // passes through loop() send nothing to the screen at all.
  String state = String(WiFi.isConnected()) + timeSource + timeValid;
  if (local.tm_min != lastMinute || state != lastState) {
    lastMinute = local.tm_min;
    lastState = state;
    drawTime(&local);
    drawDateAndStatus(&local);
  }
  // Check 5 times a second, so a new minute shows up within 0.2 s.
  delay(200);
}
