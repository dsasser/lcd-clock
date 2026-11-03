#include "settings.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>

#include "config.h"
#include "motion.h"

namespace settings {

Brightness brightness = {BRIGHT_DAY,         BRIGHT_WIND_DOWN,    BRIGHT_BEDTIME,
                         BRIGHT_STAY_IN_BED, BRIGHT_OK_TO_GET_UP, BRIGHT_TAP};
Force force = {false, Mode::Day, 0};
RevealSettings reveal = {true, 0, 0};
MotionSettings motion = {false, MOTION_IDLE_MIN, MOTION_IDLE_LEVEL, true};
uint8_t volume = 80;
ThemeId theme = ThemeId::Block;
uint32_t version = 0;

constexpr uint32_t POLL_MS = 60 * 1000;

// A change made on the clock that kismet hasn't taken yet (kismet was down).
// Kept in flash too, so a reboot doesn't lose it.
static bool pendingPush = false;
constexpr uint16_t HTTP_TIMEOUT_MS = 3000;

const char* modeKey(Mode m) {
  switch (m) {
    case Mode::WindDown: return "wind_down";
    case Mode::Bedtime: return "bedtime";
    case Mode::StayInBed: return "stay_in_bed";
    case Mode::OkToGetUp: return "ok_to_get_up";
    default: return "day";
  }
}

static bool modeFromKey(const char* k, Mode& out) {
  for (Mode m : {Mode::Day, Mode::WindDown, Mode::Bedtime, Mode::StayInBed, Mode::OkToGetUp})
    if (k && strcmp(k, modeKey(m)) == 0) {
      out = m;
      return true;
    }
  return false;
}

const char* themeKey(ThemeId t) {
  switch (t) {
    case ThemeId::Ink: return "ink";
    case ThemeId::Friendly: return "friendly";
    case ThemeId::Space: return "space";
    default: return "block";
  }
}

static ThemeId themeFromKey(const char* k) {
  for (int i = 0; i < THEME_COUNT; i++)
    if (k && strcmp(k, themeKey((ThemeId)i)) == 0) return (ThemeId)i;
  return ThemeId::Block;  // unknown (a newer page?): the original face
}

// "06:45" -> 405 minutes after midnight. null (or junk) -> -1, "not used".
static int16_t minutesOf(JsonVariantConst v) {
  const char* s = v.as<const char*>();
  if (!s || strlen(s) != 5 || s[2] != ':') return -1;
  return (s[0] - '0') * 600 + (s[1] - '0') * 60 + (s[3] - '0') * 10 + (s[4] - '0');
}

static DayPlan planOf(JsonVariantConst p) {
  return {minutesOf(p["wind_down"]), minutesOf(p["bedtime"]), minutesOf(p["stay_in_bed"]),
          minutesOf(p["ok_to_get_up"]), minutesOf(p["day_mode"])};
}

static uint8_t level(JsonVariantConst v, uint8_t fallback) {
  int x = v | (int)fallback;
  return (uint8_t)constrain(x, 1, 255);
}

// Applies one config JSON. Returns false (and changes nothing) if it doesn't parse.
static bool apply(const String& json) {
  JsonDocument doc;
  if (deserializeJson(doc, json)) return false;
  JsonVariantConst plans = doc["plans"];
  if (plans.isNull()) return false;

  Schedule s = schedule;
  s.school = planOf(plans["school"]);
  s.weekend = planOf(plans["weekend"]);
  s.summer = planOf(plans["summer"]);
  s.summerMode = doc["summer_mode"] | false;

  s.oneNight.active = false;
  JsonVariantConst night = doc["one_night"];
  const char* date = night["date"];  // "2026-10-31"
  if (date && strlen(date) == 10) {
    s.oneNight = {true, (int16_t)atoi(date), (int8_t)atoi(date + 5), (int8_t)atoi(date + 8),
                  planOf(night["plan"])};
  }
  schedule = s;

  JsonVariantConst b = doc["brightness"];
  brightness = {level(b["day"], BRIGHT_DAY),           level(b["wind_down"], BRIGHT_WIND_DOWN),
                level(b["bedtime"], BRIGHT_BEDTIME),   level(b["stay_in_bed"], BRIGHT_STAY_IN_BED),
                level(b["ok_to_get_up"], BRIGHT_OK_TO_GET_UP), level(b["tap"], BRIGHT_TAP)};

  force.active = false;
  Mode m;
  if (!doc["force"].isNull() && modeFromKey(doc["force"]["mode"], m)) {
    force = {true, m, (time_t)(doc["force"]["until"] | 0)};
  }

  volume = (uint8_t)constrain((int)(doc["volume"] | 80), 1, 100);
  theme = themeFromKey(doc["theme"] | "block");

  JsonVariantConst r = doc["reveal"];
  reveal = {r["enabled"] | true, r["play"] | 0u, r["arm"] | 0u};

  JsonVariantConst mo = doc["motion"];
  motion = {mo["enabled"] | false, (uint8_t)constrain((int)(mo["idle_min"] | (int)MOTION_IDLE_MIN), 1, 120),
            (uint8_t)constrain((int)(mo["idle_level"] | (int)MOTION_IDLE_LEVEL), 0, 255), mo["morning"] | true};

  version = doc["version"] | 0;
  return true;
}

uint8_t& levelFor(Mode m) {
  switch (m) {
    case Mode::WindDown: return brightness.windDown;
    case Mode::Bedtime: return brightness.bedtime;
    case Mode::StayInBed: return brightness.stayInBed;
    case Mode::OkToGetUp: return brightness.okToGetUp;
    default: return brightness.day;
  }
}

static String cachedJson() {
  Preferences prefs;
  prefs.begin("clock", false);
  String s = prefs.isKey("config") ? prefs.getString("config", "") : String();
  prefs.end();
  return s;
}

static void saveJson(const String& json, bool pending) {
  Preferences prefs;
  prefs.begin("clock", false);
  prefs.putString("config", json);
  prefs.putBool("pending", pending);
  prefs.end();
}

// Send the whole config, as the page's Save does. kismet bumps the version and
// answers with what it stored, which becomes the clock's copy. True when
// there's nothing left to send (taken, or refused for good).
static bool push(const String& body) {
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.begin(GATEWAY_URL "/v1/clock/config");
  http.addHeader("Content-Type", "application/json");
  const int code = http.PUT(body);
  bool ok = false;
  if (code == 200) {
    const String reply = http.getString();
    if (apply(reply)) {
      saveJson(reply, false);
      ok = true;
      Serial.printf("Settings: clock's change sent, version %lu\n", (unsigned long)version);
    }
  } else if (code >= 400 && code < 500) {
    // kismet refused it (an older gateway, or a value it doesn't accept).
    // Retrying won't help, and would block every fetch: drop it, and let the
    // next fetch put kismet's settings back.
    saveJson(body, false);
    ok = true;
    Serial.printf("Settings: kismet refused the clock's change (%d); dropped\n", code);
  } else {
    Serial.printf("Settings: sending the clock's change failed (%d); will retry\n", code);
  }
  http.end();
  return ok;
}

bool change(Mode m, uint8_t level, uint8_t newVolume, ThemeId newTheme) {
  JsonDocument doc;
  const String json = cachedJson();
  if (!json.length() || deserializeJson(doc, json)) {
    // Never heard from kismet, so there's nothing to merge into. Use the
    // values until the first fetch replaces them.
    levelFor(m) = level;
    volume = newVolume;
    theme = newTheme;
    return false;
  }
  doc["brightness"][modeKey(m)] = level;
  doc["volume"] = newVolume;
  doc["theme"] = themeKey(newTheme);
  String body;
  serializeJson(doc, body);
  apply(body);
  saveJson(body, true);
  pendingPush = !(WiFi.isConnected() && push(body));
  return !pendingPush;
}

void begin() {
  Preferences prefs;
  // Read-write, even just to read: a read-only open of a namespace that doesn't
  // exist yet (first boot) logs an nvs_open error. Read-write creates it.
  prefs.begin("clock", false);
  String cached = prefs.isKey("config") ? prefs.getString("config", "") : String();  // nothing cached until the first save
  pendingPush = prefs.getBool("pending", false);
  prefs.end();
  if (cached.length() && apply(cached)) {
    Serial.printf("Settings: version %lu from flash\n", (unsigned long)version);
  } else {
    Serial.println("Settings: built-in defaults");
  }
}

static void fetch() {
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.begin(GATEWAY_URL "/v1/clock/config");
  const char* headers[] = {"ETag"};
  http.collectHeaders(headers, 1);
  http.addHeader("If-None-Match", "\"" + String(version) + "\"");
  int code = http.GET();
  if (code == 200) {
    String body = http.getString();
    if (apply(body)) {
      Preferences prefs;
      prefs.begin("clock", false);
      prefs.putString("config", body);
      prefs.end();
      Serial.printf("Settings: version %lu from kismet, saved to flash\n", (unsigned long)version);
    } else {
      Serial.println("Settings: kismet sent something unreadable; keeping current settings");
    }
  } else if (code != 304) {
    Serial.printf("Settings: fetch failed (%d); keeping current settings\n", code);
  }
  http.end();
}

static void heartbeat(Mode mode, const char* timeSource, bool rtcOk) {
  JsonDocument doc;
  doc["firmware"] = FW_VERSION;
  doc["mode"] = modeKey(mode);
  doc["time_source"] = timeSource;
  doc["rtc"] = rtcOk;
  doc["rssi"] = WiFi.RSSI();
  doc["uptime_s"] = millis() / 1000;
  doc["config_version"] = version;
  // `::motion` is the sensor (motion.h); plain `motion` here is the settings.
  doc["motion_events"] = ::motion::events();
  doc["motion_ago_s"] = ::motion::secondsSince();
  String body;
  serializeJson(doc, body);

  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.begin(GATEWAY_URL "/v1/clock/status");
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(body);
  if (code != 200) Serial.printf("Heartbeat failed (%d)\n", code);
  http.end();
}

void poll(Mode mode, const char* timeSource, bool rtcOk) {
  static uint32_t last = 0;
  static bool done = false;  // false until the first poll after boot
  if (!WiFi.isConnected()) return;
  if (done && millis() - last < POLL_MS) return;
  last = millis();
  done = true;
  // A change from the clock's screen goes first, so the fetch doesn't undo it.
  // Still not sent? Skip the fetch too, and try both again next time.
  if (pendingPush) pendingPush = !push(cachedJson());
  if (!pendingPush) fetch();
  heartbeat(mode, timeSource, rtcOk);
}

}  // namespace settings
