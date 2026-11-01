#include "menu.h"

#include <Arduino.h>

#include "audio.h"
#include "settings.h"

namespace menu {

namespace {

constexpr int W = 480, H = 320;

// RGB565, kept uint16_t (LovyanGFX reads uint32_t as 24-bit).
constexpr uint16_t BG = 0x10A3, PANEL = 0x2124, INK = 0xFFFF, DIM = 0x8C71, GREEN = 0x7EE5, EMPTY = 0x31A6,
                   RED = 0xD9A6, GEAR = 0x8410;

// The gear: 8 x 8 pixels at scale 3, tucked into the corner. The touch area
// is bigger than the icon, for fingers.
constexpr int GEAR_X = 452, GEAR_Y = 290, GEAR_SCALE = 3;
const uint8_t GEAR_ICON[8] = {0x18, 0x5A, 0x3C, 0xE7, 0xE7, 0x3C, 0x5A, 0x18};

// Brightness steps, closer together at the dim end, where a small change shows
// most (night levels are around 10). Volume goes in tens.
const uint8_t LEVELS[] = {1, 2, 3, 5, 8, 12, 18, 25, 35, 50, 70, 90, 120, 150, 180, 210, 255};
constexpr int N_LEVELS = sizeof LEVELS;

struct Box {
  int x, y, w, h;
  bool hit(int32_t px, int32_t py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};
// Rows: brightness at y 70, volume at y 150, buttons at y 236.
constexpr Box B_MINUS{246, 70, 56, 52}, B_PLUS{404, 70, 56, 52};
constexpr Box V_MINUS{246, 150, 56, 52}, V_PLUS{404, 150, 56, 52};
constexpr Box RESTART{20, 236, 200, 60}, DONE{260, 236, 200, 60};
constexpr Box YES{20, 236, 200, 60}, NO{260, 236, 200, 60};  // the restart question

void text(LGFX& lcd, const char* s, int x, int y, int size, uint16_t color, textdatum_t datum = middle_center) {
  lcd.setFont(&fonts::Font0);
  lcd.setTextSize(size);
  lcd.setTextDatum(datum);
  lcd.setTextColor(color);
  lcd.drawString(s, x, y);
}

void button(LGFX& lcd, const Box& b, const char* label, uint16_t color) {
  lcd.fillRect(b.x, b.y, b.w, b.h, PANEL);
  lcd.drawRect(b.x, b.y, b.w, b.h, color);
  lcd.drawRect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, color);
  text(lcd, label, b.x + b.w / 2, b.y + b.h / 2, 3, color);
}

// Segmented bar between the - and + buttons, like the XP bar.
void bar(LGFX& lcd, int y, int filled, int segments) {
  const int x = 310, w = 86, h = 20, top = y + 16;
  lcd.fillRect(x, top, w, h, 0x0000);
  for (int i = 0; i < segments; i++) {
    const int x0 = x + 2 + i * (w - 4) / segments, x1 = x + 2 + (i + 1) * (w - 4) / segments - 1;
    lcd.fillRect(x0, top + 2, x1 - x0, h - 4, i < filled ? GREEN : EMPTY);
  }
}

int levelIndex(uint8_t v) {  // the step at or just below v
  int i = 0;
  while (i + 1 < N_LEVELS && LEVELS[i + 1] <= v) i++;
  return i;
}

const char* modeLabel(Mode m) {
  switch (m) {
    case Mode::WindDown: return "GET READY";
    case Mode::Bedtime: return "BEDTIME";
    case Mode::StayInBed: return "STAY IN BED";
    case Mode::OkToGetUp: return "MORNING";
    default: return "DAY";
  }
}

void drawRows(LGFX& lcd, Mode m, uint8_t level, uint8_t vol) {
  lcd.fillRect(0, 60, W, 160, BG);
  text(lcd, "BRIGHTNESS", 20, 88, 3, INK, middle_left);
  text(lcd, modeLabel(m), 20, 112, 2, DIM, middle_left);
  button(lcd, B_MINUS, "-", INK);
  button(lcd, B_PLUS, "+", INK);
  bar(lcd, 70, levelIndex(level) + 1, N_LEVELS);

  char v[12];
  snprintf(v, sizeof v, "%d%%", vol);
  text(lcd, "VOLUME", 20, 168, 3, INK, middle_left);
  text(lcd, v, 20, 192, 2, DIM, middle_left);
  button(lcd, V_MINUS, "-", INK);
  button(lcd, V_PLUS, "+", INK);
  bar(lcd, 150, (vol + 5) / 10, 10);
}

void drawButtons(LGFX& lcd, bool asking) {
  lcd.fillRect(0, 226, W, H - 226, BG);
  if (asking) {
    text(lcd, "RESTART THE CLOCK?", W / 2, 224, 2, INK);
    button(lcd, YES, "RESTART", RED);
    button(lcd, NO, "CANCEL", INK);
  } else {
    button(lcd, RESTART, "RESTART", DIM);
    button(lcd, DONE, "DONE", GREEN);
  }
}

}  // namespace

bool gearHit(int32_t x, int32_t y) { return x >= 420 && y >= 260; }

void drawGear(LGFX& lcd) {
  for (int r = 0; r < 8; r++)
    for (int c = 0; c < 8; c++)
      if (GEAR_ICON[r] & (0x80 >> c))
        lcd.fillRect(GEAR_X + c * GEAR_SCALE, GEAR_Y + r * GEAR_SCALE, GEAR_SCALE, GEAR_SCALE, GEAR);
}

void open(LGFX& lcd, Mode mode) {
  uint8_t level = settings::levelFor(mode);
  uint8_t vol = settings::volume;
  const uint8_t startLevel = level, startVol = vol;

  lcd.fillScreen(BG);
  text(lcd, "SETTINGS", W / 2, 30, 3, INK);
  drawRows(lcd, mode, level, vol);
  drawButtons(lcd, false);

  bool asking = false, was = true;  // the tap that opened the menu is still down
  uint32_t lastTouch = millis(), volumeAt = 0;
  while (millis() - lastTouch < 30000) {
    int32_t x = 0, y = 0;
    const bool touching = lcd.getTouch(&x, &y);
    const bool press = touching && !was;
    was = touching;

    if (press) {
      lastTouch = millis();
      if (asking) {
        if (YES.hit(x, y)) {
          lcd.fillScreen(0x0000);
          text(lcd, "RESTARTING...", W / 2, H / 2, 3, INK);
          delay(500);
          ESP.restart();
        }
        if (NO.hit(x, y)) {
          asking = false;
          drawButtons(lcd, false);
        }
      } else if (RESTART.hit(x, y)) {
        asking = true;
        drawButtons(lcd, true);
      } else if (DONE.hit(x, y)) {
        break;
      } else {
        const int i = levelIndex(level);
        const uint8_t oldLevel = level, oldVol = vol;
        if (B_MINUS.hit(x, y) && i > 0) level = LEVELS[i - 1];
        if (B_PLUS.hit(x, y) && i + 1 < N_LEVELS) level = LEVELS[i + 1];
        if (V_MINUS.hit(x, y) && vol > 10) vol = (vol - 1) / 10 * 10;  // 85 -> 80 -> 70
        if (V_PLUS.hit(x, y) && vol < 100) vol = min(100, (vol / 10 + 1) * 10);
        if (level != oldLevel) lcd.setBrightness(level);  // see it right away
        if (vol != oldVol) volumeAt = millis();
        if (level != oldLevel || vol != oldVol) drawRows(lcd, mode, level, vol);
      }
    }
    // A sample at the new volume, once the taps stop.
    if (volumeAt && millis() - volumeAt > 600 && !audio::busy()) {
      volumeAt = 0;
      audio::start("/test.wav", vol / 100.0f);
    }
    delay(20);
  }
  audio::stop();

  if (level != startLevel || vol != startVol) {
    const bool sent = settings::change(mode, level, vol);
    lcd.fillScreen(BG);
    text(lcd, "SAVED", W / 2, H / 2 - 16, 3, GREEN);
    text(lcd, sent ? "kismet has it too" : "kismet gets it when it's back", W / 2, H / 2 + 20, 2, DIM);
    delay(1200);
  }
}

}  // namespace menu
