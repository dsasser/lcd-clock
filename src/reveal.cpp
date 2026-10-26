#include "reveal.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>

#include "audio.h"
#include "config.h"
#include "settings.h"

namespace reveal {
namespace {

constexpr int W = 480, H = 320;

constexpr uint16_t rgb(uint32_t c) {  // 0xRRGGBB -> RGB565 (keep colors uint16_t!)
  return ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F);
}
const uint16_t SKY = rgb(0x7EC0EE), PANEL = rgb(0x1E2A3A), EDGE = rgb(0x0B0F16),
               RIM = rgb(0x4A5A70), WHITE = rgb(0xFFFFFF), GOLD = rgb(0xFFD23F),
               SHADOW = rgb(0x5A3A00), GREEN = rgb(0x7FDC2B), DIM = rgb(0x9AA8B8),
               XP_EMPTY = rgb(0x22300F), BLACK = 0x0000;

// Minecraft-ish block colors: grass, dirt, stone, gold, diamond, redstone, lapis, wool.
const uint16_t BLOCKS[] = {rgb(0x5D9C3A), rgb(0x8B5A2B), rgb(0x8A8A8A), rgb(0xF5C542),
                           rgb(0x4AEDD9), rgb(0xD12F2F), rgb(0x2E4FB5), rgb(0xF08AC0)};

// The dialog panel in the middle. Falling blocks pass behind it.
constexpr int PX = 24, PY = 50, PW = 432, PH = 180;
constexpr int CELL = 16, COLS = W / CELL, PILE_MAX = 4;  // pile tops out at y = 256

bool panelOn = false;

// fillRect, minus whatever part falls inside the panel (when it's showing).
void fillOutsidePanel(LGFX& lcd, int x, int y, int w, int h, uint16_t c) {
  const int x2 = x + w, y2 = y + h;
  if (!panelOn || x2 <= PX || x >= PX + PW || y2 <= PY || y >= PY + PH) {
    lcd.fillRect(x, y, w, h, c);
    return;
  }
  if (y < PY) lcd.fillRect(x, y, w, PY - y, c);                           // above
  if (y2 > PY + PH) lcd.fillRect(x, PY + PH, w, y2 - (PY + PH), c);       // below
  const int my = max(y, PY), mh = min(y2, PY + PH) - my;                  // beside
  if (x < PX) lcd.fillRect(x, my, PX - x, mh, c);
  if (x2 > PX + PW) lcd.fillRect(PX + PW, my, x2 - (PX + PW), mh, c);
}

// A block with a little bevel: light top-left edge, dark bottom-right edge.
void drawBlock(LGFX& lcd, int x, int y, uint16_t c) {
  const uint16_t light = lcd.color565(min(255, ((c >> 11) << 3) + 50), min(255, (((c >> 5) & 63) << 2) + 50),
                                      min(255, ((c & 31) << 3) + 50));
  const uint16_t dark = lcd.color565(((c >> 11) << 3) / 2, (((c >> 5) & 63) << 2) / 2, ((c & 31) << 3) / 2);
  fillOutsidePanel(lcd, x, y, CELL, CELL, c);
  fillOutsidePanel(lcd, x, y, CELL, 2, light);
  fillOutsidePanel(lcd, x, y, 2, CELL, light);
  fillOutsidePanel(lcd, x, y + CELL - 2, CELL, 2, dark);
  fillOutsidePanel(lcd, x + CELL - 2, y, 2, CELL, dark);
}

struct Falling {
  bool active;
  int col;
  float y, v;
  uint16_t color;
  int drawnY;  // where it is on screen now (for erasing)
};
constexpr int MAX_FALLING = 40;
Falling falling[MAX_FALLING];
uint8_t pile[COLS];

int landingY(int col) { return H - (pile[col] + 1) * CELL; }

void spawn() {
  for (auto& b : falling) {
    if (b.active) continue;
    int col = random(COLS);
    if (pile[col] >= PILE_MAX) return;  // that column is full; try again next frame
    b = {true, col, (float)-CELL, (float)random(10, 30) / 10.0f, BLOCKS[random(8)], -CELL};
    return;
  }
}

// One animation step: erase every block's old spot, then draw every new one,
// so blocks sharing a column never wipe each other.
bool stepBlocks(LGFX& lcd) {
  bool any = false;
  for (auto& b : falling)
    if (b.active) fillOutsidePanel(lcd, b.col * CELL, b.drawnY, CELL, CELL, SKY);
  for (auto& b : falling) {
    if (!b.active) continue;
    any = true;
    b.v = min(b.v + 0.35f, 9.0f);  // gravity, with a top speed
    b.y += b.v;
    const int land = landingY(b.col);
    if (b.y >= land) {
      drawBlock(lcd, b.col * CELL, land, b.color);
      pile[b.col]++;
      b.active = false;
      continue;
    }
    b.drawnY = (int)b.y;
    drawBlock(lcd, b.col * CELL, b.drawnY, b.color);
  }
  return any;
}

void text(LGFX& lcd, const char* s, int x, int y, int size, uint16_t color, int shadow = 0) {
  lcd.setFont(&fonts::Font0);
  lcd.setTextSize(size);
  lcd.setTextDatum(middle_center);
  if (shadow) {
    lcd.setTextColor(SHADOW);
    lcd.drawString(s, x + shadow, y + shadow);
  }
  lcd.setTextColor(color);
  lcd.drawString(s, x, y);
}

void drawPanel(LGFX& lcd) {
  panelOn = true;
  lcd.fillRect(PX, PY, PW, PH, EDGE);
  lcd.fillRect(PX + 4, PY + 4, PW - 8, PH - 8, PANEL);
  lcd.drawRect(PX + 6, PY + 6, PW - 12, PH - 12, RIM);
  text(lcd, "HAPPY BIRTHDAY", W / 2, PY + 30, 4, WHITE);
  text(lcd, BIRTHDAY_NAME "!", W / 2, PY + 82, 7, GOLD, 4);
}

constexpr int LEVEL_Y = PY + 136, XP_Y = PY + 156;

void levelLine(LGFX& lcd, const char* s, uint16_t color) {
  lcd.fillRect(PX + 10, LEVEL_Y - 14, PW - 20, 28, PANEL);
  text(lcd, s, W / 2, LEVEL_Y, 3, color);
}

void xpBar(LGFX& lcd, float progress) {
  const int x = PX + 40, w = PW - 80, h = 12, segs = 18;
  lcd.fillRect(x, XP_Y, w, h, BLACK);
  const int filled = (int)(progress * segs + 0.001f);
  for (int i = 0; i < segs; i++) {
    int x0 = x + 2 + i * (w - 4) / segs, x1 = x + 2 + (i + 1) * (w - 4) / segs - 2;
    lcd.fillRect(x0, XP_Y + 2, x1 - x0, h - 4, i < filled ? GREEN : XP_EMPTY);
  }
}

// The level gag, as (ms after the panel appears, text, color). Age comes from
// BIRTH_YEAR, so next year it teases "LEVEL 9" and lands on 10.
struct Beat { uint32_t at; char text[16]; uint16_t color; };

// The level celebrates the birthday NEAREST to today, past or upcoming: on
// Oct 25 2026 that's Nov 7 2026, so 9 (the rehearsal on Nov 6 says 9 too); in
// February it's still the one just past; from about May it's the next one.
int ageNow(const FaceState& now) {
  int year = 2026;  // time unknown: assume the 2026 gift opening
  if (now.timeValid) {
    year = now.local.tm_year + 1900;
    const int today = (now.local.tm_mon + 1) * 31 + now.local.tm_mday;  // rough day-of-year
    const int bday = BIRTH_MONTH * 31 + BIRTH_DAY;
    const int diff = today - bday;  // negative: this year's birthday is still ahead
    if (diff < -182) year--;        // nearer to last year's birthday
    else if (diff > 182) year++;    // nearer to next year's
  }
  return max(year - BIRTH_YEAR, 1);
}

enum class Ending { Replay, Clock };

// Waits for a tap (to the clock) or a sideways swipe (replay). Returns Clock
// after a couple of minutes untouched.
Ending waitForGesture(LGFX& lcd) {
  const uint32_t until = millis() + 120000;
  int32_t x, y, startX = -1, lastX = -1;
  while ((int32_t)(until - millis()) > 0) {
    if (lcd.getTouch(&x, &y)) {
      if (startX < 0) startX = x;
      lastX = x;
    } else if (startX >= 0) {  // finger lifted
      return abs(lastX - startX) > 100 ? Ending::Replay : Ending::Clock;
    }
    delay(20);
  }
  return Ending::Clock;
}

Ending runOnce(LGFX& lcd, const FaceState& now) {
  panelOn = false;
  memset(falling, 0, sizeof falling);
  memset(pile, 0, sizeof pile);
  lcd.setBrightness(BRIGHTNESS);
  lcd.fillScreen(SKY);

  const int age = ageNow(now);
  Beat beats[7];
  auto beat = [&](int i, uint32_t at, uint16_t color, const char* fmt, int n) {
    beats[i].at = at;
    beats[i].color = color;
    snprintf(beats[i].text, sizeof beats[i].text, fmt, n);
  };
  beat(0, 1800, WHITE, "LEVEL %d", age - 1);    // the tease: a year too young
  beat(1, 3200, DIM, "...WAIT", 0);
  beat(2, 4400, WHITE, "LEVEL %d", age * 2 + 2);
  beat(3, 4800, WHITE, "LEVEL %d", age * 5 + 2);
  beat(4, 5200, GOLD, "LEVEL 99?!", 0);
  beat(5, 6400, DIM, "NOPE.", 0);
  beat(6, 7600, GREEN, "LEVEL %d!", age);       // the real one
  constexpr uint32_t XP_FROM = 7600, XP_TO = 9400;

  const char* clip = LittleFS.exists(REVEAL_CLIP) ? REVEAL_CLIP : "/test.wav";
  const uint32_t t0 = millis();
  uint32_t panelAt = 0;
  int next = 0;
  float lastXp = -1;
  bool rain = true;

  while (true) {
    const uint32_t t = millis() - t0;
    // Rain: heavy at first, then a light drizzle until the message ends.
    if (rain) {
      if (t < 2500) {
        spawn();
        spawn();
      } else if (random(4) == 0) {
        spawn();
      }
    }
    const bool moving = stepBlocks(lcd);

    if (!panelOn && t >= 2500) {
      drawPanel(lcd);
      audio::start(clip, settings::volume / 100.0f);
      panelAt = millis();
    }
    if (panelOn) {
      const uint32_t p = millis() - panelAt;
      while (next < 7 && p >= beats[next].at) {
        levelLine(lcd, beats[next].text, beats[next].color);
        next++;
      }
      if (p >= XP_FROM) {
        float x = min(1.0f, (float)(p - XP_FROM) / (XP_TO - XP_FROM));
        if (x != lastXp) xpBar(lcd, x);
        lastXp = x;
      }
      // Stop the drizzle once the message and the gag are both done, let the
      // last blocks land, then show the hint.
      if (rain && !audio::busy() && p > XP_TO + 1000) rain = false;
      if (!rain && !moving) break;
    }
    delay(25);  // ~30 frames a second
  }

  text(lcd, "SWIPE: REPLAY     TAP: CLOCK", W / 2, 24, 2, PANEL);
  return waitForGesture(lcd);
}

Preferences prefs;
bool played = false;
// Birthday year it last played: 0 = never on a birthday, -1 = it played while
// the time wasn't known yet (settled once the clock knows the date).
int16_t lastYear = 0;
bool suppressThisBoot = false;
// Last "play" / "arm" counters handled. -1 = none seen yet: the first values
// the clock sees are adopted without acting, so a fresh install doesn't fire
// old button presses.
int64_t seenPlay = -1, seenArm = -1;

void save() {
  prefs.begin("reveal", false);
  prefs.putBool("played", played);
  prefs.putShort("year", lastYear);
  prefs.putLong64("seenPlay", seenPlay);
  prefs.putLong64("seenArm", seenArm);
  prefs.end();
}

}  // namespace

void begin() {
  prefs.begin("reveal", false);  // read-write: creates the namespace on first boot
  played = prefs.isKey("played") && prefs.getBool("played");
  lastYear = prefs.isKey("year") ? prefs.getShort("year") : 0;
  seenPlay = prefs.isKey("seenPlay") ? prefs.getLong64("seenPlay") : -1;
  seenArm = prefs.isKey("seenArm") ? prefs.getLong64("seenArm") : -1;
  prefs.end();
  Serial.printf("Reveal: %s\n", played ? "already played" : "will play on this power-on");
}

bool due(const FaceState& now) {
  if (suppressThisBoot || !settings::reveal.enabled) return false;
  if (!played) return true;
  if (!now.timeValid) return false;
  const int year = now.local.tm_year + 1900;
  const bool birthday = now.local.tm_mon + 1 == BIRTH_MONTH && now.local.tm_mday == BIRTH_DAY;
  if (lastYear == -1) {  // it played before the time was known: was that today?
    lastYear = birthday ? year : 0;
    save();
    return false;
  }
  const Mode m = now.mode.mode;
  return birthday && lastYear != year && (m == Mode::Day || m == Mode::OkToGetUp);
}

void play(LGFX& lcd, const FaceState& now) {
  Serial.println("Reveal: playing");
  while (runOnce(lcd, now) == Ending::Replay) Serial.println("Reveal: replay (swipe)");
  audio::stop();
  played = true;
  if (!now.timeValid) {
    lastYear = -1;  // settled by due() once the date is known
  } else if (now.local.tm_mon + 1 == BIRTH_MONTH && now.local.tm_mday == BIRTH_DAY) {
    lastYear = now.local.tm_year + 1900;  // played on the birthday: not again this morning
  }
  save();
  Serial.println("Reveal: done");
}

bool remoteRequest() {
  // Nothing from kismet yet (version 0 = built-in defaults): nothing to act on.
  if (settings::version == 0) return false;
  const int64_t play = settings::reveal.play, arm = settings::reveal.arm;
  if (seenPlay < 0 || seenArm < 0) {  // first contact: adopt, don't act
    seenPlay = play;
    seenArm = arm;
    save();
    return false;
  }
  if (arm != seenArm) {
    seenArm = arm;
    armForNextBoot();  // saves
  }
  if (play != seenPlay) {
    seenPlay = play;
    save();
    return true;
  }
  return false;
}

void armForNextBoot() {
  played = false;
  lastYear = 0;
  save();
  suppressThisBoot = true;
  Serial.println("Reveal: armed for the next power-on");
}

}  // namespace reveal
