#include "weather.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>

#include "config.h"

namespace weather {

namespace {

constexpr uint32_t POLL_MS = 10 * 60 * 1000;  // kismet refreshes its copy every 10 minutes
constexpr uint32_t RETRY_MS = 60 * 1000;      // after a failure, try again sooner
constexpr int64_t MAX_AGE_S = 3 * 60 * 60;    // older data than this is hidden
constexpr uint16_t HTTP_TIMEOUT_MS = 3000;

int tempF = 0;
Sky sky = Sky::Cloud;
bool day = true;
int64_t updated = 0;  // UTC seconds of kismet's data; 0 = nothing yet

// kismet's names come from the WMO weather codes (CONDITIONS in the gateway's
// main.py). Anything unknown gets a plain cloud.
Sky skyFor(const char* c) {
  if (!strcmp(c, "clear") || !strcmp(c, "mainly_clear")) return Sky::Sun;
  if (!strcmp(c, "partly_cloudy")) return Sky::PartlyCloudy;
  if (!strcmp(c, "fog")) return Sky::Fog;
  if (strstr(c, "thunderstorm")) return Sky::Storm;
  if (strstr(c, "snow")) return Sky::Snow;
  if (strstr(c, "rain") || strstr(c, "drizzle")) return Sky::Rain;
  return Sky::Cloud;
}

bool fetch() {
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.begin(GATEWAY_URL "/v1/weather");
  const int code = http.GET();
  bool ok = false;
  if (code == 200) {
    JsonDocument doc;
    if (!deserializeJson(doc, http.getString()) && doc["temp_f"].is<int>() && doc["updated"].is<int64_t>()) {
      const char* condition = doc["condition"] | "unknown";
      tempF = doc["temp_f"];
      sky = skyFor(condition);
      day = doc["is_day"] | true;  // missing (older gateway): assume daytime
      updated = doc["updated"];
      ok = true;
      Serial.printf("Weather: %d F, %s%s\n", tempF, condition, doc["stale"] ? " (stale)" : "");
    } else {
      Serial.println("Weather: kismet sent something unreadable");
    }
  } else {
    // 503: kismet has never reached Open-Meteo since it started.
    Serial.printf("Weather: fetch failed (%d)\n", code);
  }
  http.end();
  return ok;
}

}  // namespace

void poll() {
  static uint32_t last = 0, wait = 0;
  static bool tried = false;  // false until the first fetch after boot
  if (!WiFi.isConnected()) return;
  if (tried && millis() - last < wait) return;
  tried = true;
  last = millis();
  wait = fetch() ? POLL_MS : RETRY_MS;
}

Weather at(time_t t) {
  return {updated > 0 && (int64_t)t - updated < MAX_AGE_S, tempF, sky, day};
}

}  // namespace weather
