#include "jokes.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <WiFi.h>

#include "audio.h"
#include "config.h"

namespace jokes {

constexpr int MAX_JOKES = 40;
static String paths[MAX_JOKES];
static int n = 0;
static int last = -1;  // index of the last joke played; n = today's AI joke

// Today's AI joke. The ETag sits next to it on LittleFS, so an uploadfs (which
// wipes both) makes the clock download it again.
constexpr const char* DAILY = "/daily.wav";
constexpr const char* DAILY_TMP = "/daily.tmp";
constexpr const char* DAILY_TAG = "/daily.etag";
constexpr uint32_t DAILY_POLL_MS = 60 * 1000;  // a "New joke" from the page arrives within a minute
constexpr int DAILY_MAX = 320000;  // the gateway's cap too (about 20 s)
static bool dailyFresh = false;    // arrived since the last tap: play it first

void begin() {
  n = 0;
  File dir = LittleFS.open("/jokes");
  if (!dir || !dir.isDirectory()) {
    Serial.println("Jokes: no /jokes folder");
    return;
  }
  for (File f = dir.openNextFile(); f && n < MAX_JOKES; f = dir.openNextFile()) {
    String name = f.name();  // just the file name, e.g. "tts-1.wav"
    if (!f.isDirectory() && name.endsWith(".wav")) paths[n++] = "/jokes/" + name;
  }
  Serial.printf("Jokes: %d found\n", n);
}

bool play(float volume) {
  const bool haveDaily = LittleFS.exists(DAILY);
  if (haveDaily && dailyFresh) {
    dailyFresh = false;
    last = n;
    return audio::start(DAILY, volume);
  }
  const int total = n + (haveDaily ? 1 : 0);  // index n is today's joke
  if (total == 0) return false;
  int pick = random(total);
  if (total > 1 && pick == last) pick = (pick + 1 + random(total - 1)) % total;  // never twice in a row
  last = pick;
  return audio::start(pick == n ? DAILY : paths[pick].c_str(), volume);
}

int count() { return n; }

static String savedTag() {
  if (!LittleFS.exists(DAILY) || !LittleFS.exists(DAILY_TAG)) return "";
  File f = LittleFS.open(DAILY_TAG, "r");
  String tag = f.readString();
  f.close();
  return tag;
}

static void dropDaily() {
  LittleFS.remove(DAILY);
  LittleFS.remove(DAILY_TAG);
  dailyFresh = false;
}

static bool looksLikeWav(const char* path) {
  File f = LittleFS.open(path, "r");
  uint8_t h[12] = {0};
  const bool ok = f && f.read(h, sizeof h) == sizeof h && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4);
  f.close();
  return ok;
}

// Download into a temp file, check it, then rename it into place, so a cut
// connection never leaves half a joke.
static void fetchDaily() {
  HTTPClient http;
  http.setTimeout(5000);
  http.begin(GATEWAY_URL "/v1/clock/joke");
  const char* headers[] = {"ETag"};
  http.collectHeaders(headers, 1);
  const String tag = savedTag();
  if (tag.length()) http.addHeader("If-None-Match", tag);
  const int code = http.GET();

  if (code == 404) {
    if (LittleFS.exists(DAILY)) {
      dropDaily();
      Serial.println("Daily joke: kismet has none; removed ours");
    }
  } else if (code == 200) {
    const int len = http.getSize();
    dropDaily();  // make room first; the new one replaces it
    const int freeBytes = (int)(LittleFS.totalBytes() - LittleFS.usedBytes());
    if (len <= 44 || len > DAILY_MAX || len + 8192 > freeBytes) {
      Serial.printf("Daily joke: skipped (%d bytes, %d free)\n", len, freeBytes);
    } else {
      File out = LittleFS.open(DAILY_TMP, "w");
      WiFiClient* in = http.getStreamPtr();
      uint8_t buf[512];
      int got = 0;
      uint32_t lastData = millis();
      while (out && got < len && millis() - lastData < 5000) {
        const int avail = in->available();
        if (avail <= 0) {
          if (!http.connected()) break;
          delay(1);
          continue;
        }
        const int r = in->readBytes(buf, min(avail, (int)sizeof buf));
        out.write(buf, r);
        got += r;
        lastData = millis();
      }
      out.close();
      if (got == len && looksLikeWav(DAILY_TMP) && LittleFS.rename(DAILY_TMP, DAILY)) {
        File t = LittleFS.open(DAILY_TAG, "w");
        t.print(http.header("ETag"));
        t.close();
        dailyFresh = true;
        Serial.printf("Daily joke: new one, %d bytes\n", len);
      } else {
        LittleFS.remove(DAILY_TMP);
        Serial.printf("Daily joke: download failed (%d of %d bytes)\n", got, len);
      }
    }
  } else if (code != 304) {
    Serial.printf("Daily joke: fetch failed (%d)\n", code);
  }
  http.end();
}

void poll() {
  static uint32_t lastPoll = 0;
  static bool tried = false;  // false until the first check after boot
  if (!WiFi.isConnected() || audio::busy()) return;  // never replace a clip mid-play
  if (tried && millis() - lastPoll < DAILY_POLL_MS) return;
  tried = true;
  lastPoll = millis();
  fetchDaily();
}

}  // namespace jokes
