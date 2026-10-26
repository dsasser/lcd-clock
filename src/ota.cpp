#include "ota.h"

#include <Arduino.h>
#include <ArduinoOTA.h>

#include "config.h"

namespace ota {

static LGFX* screen = nullptr;
static bool started = false;
static bool redraw = false;
static int lastPct = -1;  // last percentage drawn; reset when an update starts
constexpr uint16_t BG = 0x0000, GREEN = 0x7EE5, DARK = 0x2180, WHITE = 0xFFFF;  // RGB565

// A Minecraft-style XP bar, like the wake-up bar, filling with the upload.
static void drawProgress(unsigned int done, unsigned int total) {
  int pct = total ? (int)(100ULL * done / total) : 0;
  if (pct == lastPct) return;  // redraw only when the number changes
  lastPct = pct;
  const int x = 30, y = 200, w = 420, h = 20;
  screen->fillRect(x + 2, y + 2, (w - 4) * pct / 100, h - 4, GREEN);
  char label[8];
  snprintf(label, sizeof label, "%d%%", pct);
  screen->fillRect(190, 236, 100, 24, BG);
  screen->setTextColor(WHITE);
  screen->drawString(label, 240, 248);
}

void begin(LGFX& lcd) {
  screen = &lcd;
  ArduinoOTA.setHostname("lcd-clock");  // reachable as lcd-clock.local (mDNS)
  ArduinoOTA.setPassword(OTA_PASSWORD);  // from secrets.ini, via a build flag

  ArduinoOTA.onStart([]() {
    lastPct = -1;
    digitalWrite(PIN_AMP_EN, HIGH);  // amp off: no noise while flash is busy
    screen->setBrightness(BRIGHTNESS);
    screen->fillScreen(BG);
    screen->setFont(&fonts::Font0);
    screen->setTextSize(3);
    screen->setTextDatum(middle_center);
    screen->setTextColor(WHITE);
    screen->drawString("Updating...", 240, 120);
    screen->setTextSize(2);
    screen->drawString("don't unplug", 240, 160);
    screen->fillRect(30, 200, 420, 20, DARK);
    Serial.println("OTA: update starting");
  });
  ArduinoOTA.onProgress(drawProgress);
  ArduinoOTA.onEnd([]() {
    screen->drawString("Done! Restarting", 240, 290);
    Serial.println("OTA: done, rebooting into the new firmware");
  });
  ArduinoOTA.onError([](ota_error_t err) {
    // The old firmware is untouched; the next loop() redraws the clock.
    const char* why = err == OTA_AUTH_ERROR      ? "wrong password"
                      : err == OTA_BEGIN_ERROR   ? "not enough space"
                      : err == OTA_CONNECT_ERROR ? "couldn't connect back to the Mac"
                      : err == OTA_RECEIVE_ERROR ? "upload interrupted"
                                                 : "couldn't finish";
    Serial.printf("OTA: failed (%s); still running the old firmware\n", why);
    screen->fillScreen(BG);
    redraw = true;
  });

  ArduinoOTA.begin();
  started = true;
  Serial.println("OTA: ready as lcd-clock.local");
}

void handle() {
  if (started) ArduinoOTA.handle();
}

bool takeRedraw() {
  bool r = redraw;
  redraw = false;
  return r;
}

}  // namespace ota
