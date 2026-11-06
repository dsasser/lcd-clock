// LCD clock: Block world face, sleep/wake modes from the schedule.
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
//   black, then draw the digits" shows a black flash in between. The theme
//   keeps that brief by redrawing only the parts that changed (see face.h).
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
#include "audio.h"
#include "face.h"
#include "jokes.h"
#include "menu.h"
#include "motion.h"
#include "ota.h"
#include "reveal.h"
#include "schedule.h"
#include "secrets.h"
#include "settings.h"
#include "special.h"
#include "weather.h"

// The display object. All drawing calls straight to `lcd` go to the panel
// over SPI immediately, so the viewer can watch them happen.
static LGFX lcd;

static RTC_DS3231 rtc;

static bool rtcPresent = false;
static bool timeValid = false;
static const char* timeSource = "none";
// `volatile` because onNtpSync() runs in a different FreeRTOS task than
// loop(). It tells the compiler "re-read this from memory every time", so
// loop() actually sees the change instead of a cached copy.
static volatile bool ntpJustSynced = false;  // set by the SNTP task, handled in loop()

constexpr int W = 480, H = 320;  // landscape
// uint16_t, not uint32_t: LovyanGFX reads a color's C++ type as its format.
// uint16_t = RGB565, uint32_t = RGB888. As uint32_t, TFT_RED (0xF800) became
// RGB888 0x00F800, which is green.
constexpr uint16_t BG = TFT_BLACK;

// The BOOT button (IO0, LOW when pressed) steps through a preview of every mode
// with sample times, so the face can be checked without waiting for bedtime.
constexpr int PIN_BOOT = 0;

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

// Looks for the DS3231 with the configured pins, then with SDA and SCL swapped,
// so a cable wired either way round works. (Ours was crossed at first; after
// remounting, the other order turned up. The ESP32 can put I2C on any pins.)
static bool findRtc() {
  const int orders[2][2] = {{PIN_I2C_SDA, PIN_I2C_SCL}, {PIN_I2C_SCL, PIN_I2C_SDA}};
  for (auto& o : orders) {
    Wire.end();
    // I2C is a two-wire bus (data + clock). Wire.begin picks which GPIOs carry it.
    Wire.begin(o[0], o[1]);
    if (rtc.begin(&Wire)) {  // false if nothing answers at the DS3231's address
      Serial.printf("RTC: found (SDA IO%d, SCL IO%d)\n", o[0], o[1]);
      return true;
    }
  }
  return false;
}

// Boot: trust the RTC only if it kept running (battery present, never lost power).
static void loadTimeFromRtc() {
  rtcPresent = findRtc();
  if (!rtcPresent) {
    Serial.println("RTC: not found (will keep checking)");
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

// Preview: 0 = live time. 1-5 = a sample time in each mode (weekday, hour, minute).
struct PreviewTime { int wday, hour, min; };
constexpr PreviewTime PREVIEWS[] = {
    {6, 15, 42},  // Saturday 3:42 PM: day
    {4, 20, 45},  // Thursday 8:45 PM: get ready for bed
    {4, 21, 15},  // Thursday 9:15 PM: bedtime
    {1, 6, 15},   // Monday 6:15 AM: stay in bed, XP bar half full
    {1, 6, 50},   // Monday 6:50 AM: OK to get up
};
constexpr int PREVIEW_COUNT = sizeof PREVIEWS / sizeof PREVIEWS[0];
static int preview = 0;

// BOOT button: a short press steps the preview; holding it 3 s arms the
// birthday reveal for the next power-on (rehearsal, then again before wrapping).
enum class BootEvent { None, Short, Long };

static BootEvent bootEvent() {
  static uint32_t downSince = 0;
  static bool longSent = false;
  const bool down = digitalRead(PIN_BOOT) == LOW;
  if (down && downSince == 0) {
    downSince = millis();
    longSent = false;
  }
  if (down && !longSent && millis() - downSince >= 3000) {
    longSent = true;
    return BootEvent::Long;
  }
  if (!down && downSince != 0) {
    const bool wasLong = longSent;
    downSince = 0;
    if (!wasLong) return BootEvent::Short;
  }
  return BootEvent::None;
}

// Hidden replay: 5 taps in the top-left corner within 3 seconds.
static bool cornerTaps(bool pressEdge, int32_t x, int32_t y) {
  static uint32_t first = 0;
  static int count = 0;
  if (!pressEdge) return false;
  if (x > 80 || y > 80) {
    count = 0;
    return false;
  }
  if (count == 0 || millis() - first > 3000) {
    first = millis();
    count = 0;
  }
  if (++count >= 5) {
    count = 0;
    return true;
  }
  return false;
}

static Theme& faceFor(ThemeId t) {
  switch (t) {
    case ThemeId::Ink: return inkTheme();
    case ThemeId::Friendly: return friendlyTheme();
    case ThemeId::Space: return spaceTheme();
    default: return blockTheme();
  }
}

// Levels come from the settings page (or config.h defaults until it answers).
static uint8_t brightnessFor(Mode m) {
  const Brightness& b = settings::brightness;
  switch (m) {
    case Mode::WindDown: return b.windDown;
    case Mode::Bedtime: return b.bedtime;
    case Mode::StayInBed: return b.stayInBed;
    case Mode::OkToGetUp: return b.okToGetUp;
    default: return b.day;
  }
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
  lcd.setRotation(ROTATION);  // landscape, the right way up in the carrier (config.h)
  // The pixels don't make light; an LED backlight behind them does. Brightness
  // is set by PWM: switching the backlight on and off very fast, where 0-255
  // is the fraction of time it's on.
  lcd.setBrightness(BRIGHTNESS);
  // Map the touch panel's raw readings to screen pixels. The values came from
  // tapping four corner markers once (touch-cal target), in this same rotation.
  lcd.setTouchCalibrate(const_cast<uint16_t*>(TOUCH_CAL));
  if (SHOW_COLOR_TEST) colorTest();
  lcd.fillScreen(BG);

  pinMode(PIN_BOOT, INPUT_PULLUP);

  audio::begin();   // mounts the clip files and sets up I2S playback
  reveal::begin();  // has the birthday reveal played yet?
  jokes::begin();   // lists /jokes/*.wav
  motion::begin();  // AM312 on IO35 (does nothing until the page turns it on)
  loadTimeFromRtc();
  settings::begin();  // last settings from flash, so kismet being down doesn't matter
  startNetworkTime();
}

void loop() {
  // `static` locals keep their value between loop() calls (they're set up
  // once, not on every call).
  static FaceState last;
  static bool drawn = false;   // false until the first full draw
  static int lastPreview = 0;
  static uint8_t lastBrightness = 0;
  static uint32_t boostUntil = 0;  // millis() when a tap's brightness boost ends
  static uint32_t activeAt = 0;    // millis() of the last motion or touch (Day screen dimming)
  static bool dozing = false;      // the Day screen is dimmed for no motion

  // RTC missing (unplugged, or plugged in after boot)? Look again every 30 s.
  static uint32_t lastRtcCheck = 0;
  if (!rtcPresent && millis() - lastRtcCheck > 30000) {
    lastRtcCheck = millis();
    if (findRtc()) {
      rtcPresent = true;
      if (timeValid) {
        rtc.adjust(DateTime((uint32_t)time(nullptr)));  // give it the current time
      } else if (!rtc.lostPower()) {
        struct timeval tv = {(time_t)rtc.now().unixtime(), 0};  // or take its time
        settimeofday(&tv, nullptr);
        timeValid = true;
        timeSource = "RTC";
      }
    }
  }

  // Handle the flag the SNTP task raised. Doing the work here, in loop(),
  // keeps all I2C and drawing on one task.
  if (ntpJustSynced) {
    ntpJustSynced = false;
    timeValid = true;
    timeSource = "NTP";
    if (rtcPresent) rtc.adjust(DateTime((uint32_t)time(nullptr)));  // save fresh UTC to the RTC
    Serial.println("NTP: synced from " NTP_SERVER);
  }

  // OTA: start listening once Wi-Fi is up, then check for an update every pass.
  static bool otaReady = false;
  if (!otaReady && WiFi.isConnected()) {
    ota::begin(lcd);
    otaReady = true;
  }
  ota::handle();
  if (ota::takeRedraw()) drawn = false;  // a failed update cleared the screen

  switch (bootEvent()) {
    case BootEvent::Short:
      preview = (preview + 1) % (PREVIEW_COUNT + 1);
      Serial.printf("Preview: %s\n", preview ? "on" : "off (live time)");
      break;
    case BootEvent::Long:
      reveal::armForNextBoot();
      lcd.fillScreen(0x0000);
      lcd.setFont(&fonts::Font0);
      lcd.setTextSize(3);
      lcd.setTextDatum(middle_center);
      lcd.setTextColor(0xFFFF);
      lcd.drawString("Reveal armed for", W / 2, H / 2 - 20);
      lcd.drawString("the next power-on", W / 2, H / 2 + 20);
      delay(2500);
      drawn = false;
      break;
    case BootEvent::None:
      break;
  }

  // One touch read per pass: used for the hidden replay and the night boost.
  // getTouch() asks the XPT2046 over the shared SPI bus; 0 = nothing pressed.
  static bool wasTouching = false;
  int32_t tx = 0, ty = 0;
  const bool touching = lcd.getTouch(&tx, &ty);
  bool pressEdge = touching && !wasTouching;
  wasTouching = touching;

  // Motion and touch both count as "someone's here". A tap that wakes a dozing
  // screen only wakes it: no joke, gear or corner tap from that press.
  const bool moved = motion::poll();
  if (moved || touching) activeAt = millis();
  if (dozing && pressEdge) pressEdge = false;

  // time() = UTC seconds since 1970. localtime_r() applies the TZ rule
  // (including DST) and splits it into hour, minute, weekday, etc.
  FaceState now{};
  time_t t = time(nullptr);
  localtime_r(&t, &now.local);
  now.timeValid = timeValid;
  if (preview) {
    const PreviewTime& p = PREVIEWS[preview - 1];
    now.local.tm_wday = p.wday;
    now.local.tm_hour = p.hour;
    now.local.tm_min = p.min;
    now.local.tm_sec = 0;
    now.timeValid = true;
  }
  now.mode = modeAt(now.local, schedule);

  // "Hold this mode until..." from the settings page wins over the schedule
  // until its time passes. The preview still wins over both.
  const Force& f = settings::force;
  if (!preview && f.active && now.timeValid && t < f.until && f.mode != now.mode.mode) {
    now.mode = {f.mode, f.mode == Mode::OkToGetUp ? 1.0f : 0.0f, -1};
  }

  // Birthday reveal: first power-on, the birthday morning, or the hidden corner
  // taps. It takes over the screen until he taps through to the clock.
  if (!preview && (reveal::due(now) || reveal::remoteRequest() || cornerTaps(pressEdge, tx, ty))) {
    reveal::play(lcd, now);
    drawn = false;        // redraw the whole face
    lastBrightness = 0;   // and set the backlight again
    wasTouching = true;   // the tap that ended the reveal isn't a new press
    activeAt = millis();  // someone was just here: don't doze straight after
  }

  // The gear (bottom-right) opens the on-screen settings, on any screen.
  if (pressEdge && menu::gearHit(tx, ty)) {
    menu::open(lcd, now.mode.mode);
    drawn = false;        // redraw the whole face
    lastBrightness = 0;   // and set the backlight again
    wasTouching = true;   // the tap that closed the menu isn't a new press
    activeAt = millis();
  }

  // Tap for a joke: day screens only, never at night, not while one is playing,
  // and not in the top-left corner (the hidden reveal replay) or on the gear.
  const bool corner = (tx <= 80 && ty <= 80) || menu::gearHit(tx, ty);
  const Mode jm = now.mode.mode;
  if (!preview && pressEdge && !corner && (jm == Mode::Day || jm == Mode::OkToGetUp) && !audio::busy()) {
    jokes::play(settings::volume / 100.0f);
  }
  now.talking = audio::busy();
  if (timeValid) now.wx = weather::at(t);
  // Countdowns and special days, on the Day screen. Worked out once a minute;
  // a countdown takes turns with the weekday every 8 s, the day itself stays.
  static char line[28] = "";
  static bool allDay = false;
  static int lineMinute = -1;
  if (now.timeValid && now.local.tm_min != lineMinute) {
    lineMinute = now.local.tm_min;
    allDay = special::lineFor(now.local, line, sizeof line);
  }
  if (now.timeValid && line[0] && (allDay || (millis() / 8000) % 2))
    strlcpy(now.banner, line, sizeof now.banner);

  // Good morning screen: the first motion of the morning gets a greeting in
  // place of "Good morning!" for a minute. The countdown banner is Day-only.
  static int greetedDay = -1;  // tm_yday of the last greeting
  static uint32_t greetUntil = 0;
  const MotionSettings& ms = settings::motion;
  if (now.mode.mode == Mode::OkToGetUp) {
    now.banner[0] = '\0';
    if (!preview && ms.enabled && ms.morning && moved && now.local.tm_yday != greetedDay) {
      greetedDay = now.local.tm_yday;
      greetUntil = millis() + MORNING_GREETING_MS;
      Serial.println("Motion: good morning greeting");
    }
    if ((int32_t)(greetUntil - millis()) > 0) strlcpy(now.banner, MORNING_GREETING, sizeof now.banner);
  }

  // The theme redraws only what changed since `last`. A preview change, a new
  // theme or the first pass redraws everything.
  static ThemeId lastTheme = settings::theme;
  Theme& face = faceFor(settings::theme);
  bool full = !drawn || preview != lastPreview || settings::theme != lastTheme;
  lastTheme = settings::theme;

  // Backlight: the mode's level, or the tap level for a while after a tap at night.
  const Mode m = now.mode.mode;
  const bool night = m == Mode::WindDown || m == Mode::Bedtime || m == Mode::StayInBed;
  if (night && touching) boostUntil = millis() + TAP_BOOST_MS;
  // Subtracting and casting to signed keeps this right when millis() wraps (every 49 days).
  const bool boosted = night && (int32_t)(boostUntil - millis()) > 0;
  uint8_t level = boosted ? max(brightnessFor(m), settings::brightness.tap) : brightnessFor(m);
  // Day screen with nobody around: dim (or off) until motion or a tap.
  const bool wasDozing = dozing;
  dozing = !preview && ms.enabled && m == Mode::Day && millis() - activeAt > ms.idleMin * 60000UL;
  if (dozing) level = ms.idleLevel;
  if (dozing != wasDozing) Serial.printf("Motion: screen %s\n", dozing ? "dozing" : "awake");
  if (level != lastBrightness) {
    lcd.setBrightness(level);
    lastBrightness = level;
  }

  if (full || now.mode.mode != last.mode.mode) {
    Serial.printf("Mode: %s (time %s, RTC %s, WiFi %s)\n", modeName(now.mode.mode), timeSource,
                  rtcPresent ? "ok" : "missing", WiFi.isConnected() ? "ok" : "--");
  }
  face.draw(lcd, now, full ? nullptr : &last);
  // The face repaints its bottom strip now and then, so put the gear back
  // once a second (a few dozen tiny rectangles; nothing visible flickers).
  static uint32_t gearAt = 0;
  if (full || millis() - gearAt > 1000) {
    menu::drawGear(lcd, face.gearColor(now.mode.mode));
    gearAt = millis();
  }
  last = now;
  drawn = true;
  lastPreview = preview;

  // Settings from kismet and the heartbeat, about once a minute. After the
  // drawing, so a slow kismet only delays the next check, not this minute.
  // Waits for a valid time, so the first heartbeat doesn't report "no time".
  if (timeValid) settings::poll(now.mode.mode, timeSource, rtcPresent);
  if (timeValid) weather::poll();  // every 10 minutes
  if (timeValid) jokes::poll();    // today's AI joke, checked every minute

  // 20 passes a second: fast enough to catch quick taps; drawing only happens
  // when something changed, so most passes are just a touch read.
  delay(50);
}
