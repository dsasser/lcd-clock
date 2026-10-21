// LCD clock skeleton: big time, date, day of week.
//
// Time sources, in order of trust:
//   1. NTP from kismet (192.168.1.115). Each sync is written back to the RTC.
//   2. DS3231 RTC (stores UTC). Sets the clock at boot, before Wi-Fi is up.
//   3. Nothing: show "--:--" rather than a wrong time.

#include <Arduino.h>
#include <RTClib.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_sntp.h>
#include <sys/time.h>
#include <time.h>

#include "config.h"
#include "display.h"
#include "secrets.h"

static LGFX lcd;
static LGFX_Sprite timeSprite(&lcd);  // drawn off-screen, then pushed: no flicker
static RTC_DS3231 rtc;

static bool rtcPresent = false;
static bool timeValid = false;
static const char* timeSource = "none";
static volatile bool ntpJustSynced = false;  // set by the SNTP task, handled in loop()

constexpr int W = 480, H = 320;  // landscape
constexpr int TIME_Y = 60, TIME_H = 130;
constexpr uint32_t BG = TFT_BLACK, FG = TFT_WHITE, DIM = 0x7BEF;  // 0x7BEF = mid grey

static void onNtpSync(struct timeval*) { ntpJustSynced = true; }

static void colorTest() {
  const struct { uint32_t c; const char* name; } bars[] = {
      {TFT_RED, "RED"}, {TFT_GREEN, "GREEN"}, {TFT_BLUE, "BLUE"}};
  lcd.setFont(&fonts::FreeSansBold18pt7b);
  lcd.setTextDatum(middle_center);
  for (int i = 0; i < 3; i++) {
    lcd.fillRect(i * W / 3, 0, W / 3, H, bars[i].c);
    lcd.setTextColor(TFT_WHITE, bars[i].c);
    lcd.drawString(bars[i].name, i * W / 3 + W / 6, H / 2);
  }
  delay(2000);
}

// Boot: trust the RTC only if it kept running (battery present, never lost power).
static void loadTimeFromRtc() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  rtcPresent = rtc.begin(&Wire);
  if (!rtcPresent) {
    Serial.println("RTC: not found");
    return;
  }
  if (rtc.lostPower()) {
    Serial.println("RTC: lost power, waiting for NTP");
    return;
  }
  struct timeval tv = {(time_t)rtc.now().unixtime(), 0};
  settimeofday(&tv, nullptr);
  timeValid = true;
  timeSource = "RTC";
  Serial.println("RTC: clock set from RTC");
}

static void startNetworkTime() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("lcd-clock");
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);  // non-blocking; the clock runs meanwhile

  sntp_set_time_sync_notification_cb(onNtpSync);
  configTzTime(TZ_POSIX, NTP_SERVER);  // also sets TZ for localtime_r
}

static void drawTime(const tm* t) {
  char hhmm[6] = "--:--";
  if (timeValid) {
    int hour = t->tm_hour;
    if (!CLOCK_24H) hour = hour % 12 == 0 ? 12 : hour % 12;
    snprintf(hhmm, sizeof hhmm, "%d:%02d", hour, t->tm_min);
  }
  timeSprite.fillScreen(BG);
  timeSprite.setFont(&fonts::Font7);  // 7-segment digits, scaled 2x = ~96 px tall
  timeSprite.setTextSize(2);
  timeSprite.setTextColor(FG);
  timeSprite.setTextDatum(middle_center);
  timeSprite.drawString(hhmm, W / 2, TIME_H / 2);
  timeSprite.pushSprite(0, TIME_Y);
}

static void drawDateAndStatus(const tm* t) {
  lcd.fillRect(0, TIME_Y + TIME_H, W, H - TIME_Y - TIME_H, BG);
  lcd.fillRect(0, 0, W, TIME_Y, BG);
  lcd.setTextDatum(middle_center);

  if (timeValid) {
    char line[40];
    strftime(line, sizeof line, "%A", t);
    lcd.setFont(&fonts::FreeSansBold18pt7b);
    lcd.setTextColor(FG);
    lcd.drawString(line, W / 2, TIME_Y + TIME_H + 30);
    strftime(line, sizeof line, "%B %-d, %Y", t);
    lcd.setFont(&fonts::FreeSans12pt7b);
    lcd.drawString(line, W / 2, TIME_Y + TIME_H + 72);
    if (!CLOCK_24H) {
      lcd.setFont(&fonts::FreeSansBold12pt7b);
      lcd.drawString(t->tm_hour < 12 ? "AM" : "PM", W / 2, TIME_Y - 16);
    }
  }

  // Bring-up status line. Remove once the clock face is designed.
  char status[64];
  snprintf(status, sizeof status, "WiFi %s  |  time %s  |  RTC %s",
           WiFi.isConnected() ? "ok" : "--", timeSource, rtcPresent ? "ok" : "missing");
  lcd.setFont(&fonts::Font2);
  lcd.setTextColor(DIM);
  lcd.drawString(status, W / 2, H - 12);
}

void setup() {
  pinMode(PIN_AMP_EN, OUTPUT);
  digitalWrite(PIN_AMP_EN, HIGH);  // amp off
  for (int pin : {PIN_LED_R, PIN_LED_G, PIN_LED_B}) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);  // LED off
  }
  Serial.begin(115200);

  lcd.init();
  lcd.setRotation(1);  // landscape. Try 3 if it's upside down in the stand
  lcd.setBrightness(BRIGHTNESS);
  if (SHOW_COLOR_TEST) colorTest();
  lcd.fillScreen(BG);

  timeSprite.setColorDepth(8);  // 480x130 at 8 bit = 62 KB; 16 bit would crowd Wi-Fi
  timeSprite.createSprite(W, TIME_H);

  loadTimeFromRtc();
  startNetworkTime();
}

void loop() {
  static int lastMinute = -1;
  static String lastState;

  if (ntpJustSynced) {
    ntpJustSynced = false;
    timeValid = true;
    timeSource = "NTP";
    if (rtcPresent) rtc.adjust(DateTime((uint32_t)time(nullptr)));
    Serial.println("NTP: synced from " NTP_SERVER);
  }

  time_t now = time(nullptr);
  tm local;
  localtime_r(&now, &local);

  String state = String(WiFi.isConnected()) + timeSource + timeValid;
  if (local.tm_min != lastMinute || state != lastState) {
    lastMinute = local.tm_min;
    lastState = state;
    drawTime(&local);
    drawDateAndStatus(&local);
  }
  delay(200);
}
