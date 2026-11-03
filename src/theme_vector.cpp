// Three faces that share one layout: Night ink, Big and friendly, and Space.
// They differ in colors, the font of the big time (bitmaps from
// tools/make-digits.py), the motifs and the bottom strip. Designs: the "Clock
// Face Directions" mockups (Night ink, Big and friendly); Space is new.
//
// Screen layout (landscape, 480 x 320):
//   y   0 ..  55   top bar: mode icon + label, weekday, weather
//   y  56 .. 273   the time, centered, with AM/PM; motifs around it
//   y 274 .. 319   bottom strip: checker / progress track / horizon
// Only the time's own rectangle is erased each minute, so motifs drawn around
// it (stars, wisteria) stay put.

#include <Arduino.h>

#include "bigdigits.h"
#include "face.h"
#include "fonts/digits_friendly.h"
#include "fonts/digits_ink.h"
#include "fonts/digits_space.h"

namespace {

constexpr int W = 480, H = 320, TOP_H = 56, BOTTOM_H = 46, GAP = 4;

constexpr uint16_t rgb(uint32_t c) {
  return ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F);
}

struct Palette {
  uint16_t bg, label, sub, digit, icon, accent, track;
};

enum class Look : uint8_t { Ink, Friendly, Space };

struct Style {
  Look look;
  const BigFont& font;
  Palette day, wind, bed, stay, ok;
  const Palette& forMode(Mode m) const {
    switch (m) {
      case Mode::WindDown: return wind;
      case Mode::Bedtime: return bed;
      case Mode::StayInBed: return stay;
      case Mode::OkToGetUp: return ok;
      default: return day;
    }
  }
};

//                    bg        label     sub       digit     icon      accent    track
const Style INK{Look::Ink, digits_ink::FONT,
    {rgb(0x1A2124), rgb(0xCFC6B0), rgb(0x9A937F), rgb(0xEFE6D0), rgb(0xCFC6B0), rgb(0x2F8A5F), rgb(0x0C0F10)},
    {rgb(0x10131A), rgb(0xB0A8DA), rgb(0x6A6490), rgb(0xC4BEEA), rgb(0xC9C2E8), rgb(0x24382F), rgb(0x0A0C0E)},
    {rgb(0x0C0F14), rgb(0x9E96D0), rgb(0x5E5880), rgb(0xB4AEE0), rgb(0xC9C2E8), rgb(0x1C2C26), rgb(0x0A0C0E)},
    {rgb(0x15111A), rgb(0xE3A447), rgb(0x8A7C95), rgb(0xE8C08A), rgb(0xE3A447), rgb(0x2F8A5F), rgb(0x241D2A)},
    {rgb(0x1C1712), rgb(0x8FD19E), rgb(0xA8987E), rgb(0xF6EEDB), rgb(0xE4572E), rgb(0x3FB37A), rgb(0x0C0F10)}};

const Style FRIENDLY{Look::Friendly, digits_friendly::FONT,
    {rgb(0xFFF4DC), rgb(0x6A5D48), rgb(0x8A7D68), rgb(0x26304A), rgb(0xFFB400), rgb(0x9EC9EF), rgb(0xEADFC4)},
    {rgb(0x1D1E36), rgb(0xB4AEF0), rgb(0x6E70A0), rgb(0xA6ACEA), rgb(0xA9A3E8), rgb(0x9EC9EF), rgb(0x2C2D4C)},
    {rgb(0x141526), rgb(0x9E98E0), rgb(0x5A5C88), rgb(0x8C92D8), rgb(0xA9A3E8), rgb(0x9EC9EF), rgb(0x24253E)},
    {rgb(0x1E1626), rgb(0xFF8A4C), rgb(0x8E7A99), rgb(0xE0A8D0), rgb(0xFF8A4C), rgb(0xFFC15E), rgb(0x3A2C44)},
    {rgb(0xFFF3B8), rgb(0x1F7A44), rgb(0x7A6A2A), rgb(0x24324A), rgb(0xFFB400), rgb(0x3FAE5F), rgb(0xE8DA98)}};

const Style SPACE{Look::Space, digits_space::FONT,
    {rgb(0x0B1A3A), rgb(0x9FC4FF), rgb(0x6F8CC8), rgb(0xE8F0FF), rgb(0xFFD25A), rgb(0x5FD3FF), rgb(0x1B3566)},
    {rgb(0x08102A), rgb(0xB8B4FF), rgb(0x6A70B0), rgb(0xC8D0FF), rgb(0xD8D4FF), rgb(0x5FD3FF), rgb(0x16224A)},
    {rgb(0x03050F), rgb(0x9AA4E8), rgb(0x56609A), rgb(0xA8B4F0), rgb(0xD8D4FF), rgb(0x4A6CC0), rgb(0x0E1430)},
    {rgb(0x0D0820), rgb(0xFFA45C), rgb(0x9A88B8), rgb(0xFFD0A0), rgb(0xFFA45C), rgb(0xFF6A3D), rgb(0x2A2048)},
    {rgb(0x10285C), rgb(0x7FE08A), rgb(0x9FB8E8), rgb(0xFFFFFF), rgb(0xFFD25A), rgb(0xFF6A3D), rgb(0x24407C)}};

int timeTop(const Style& s) { return TOP_H + (H - TOP_H - BOTTOM_H - s.font.height) / 2; }

const char* modeLabel(Mode m) {
  switch (m) {
    case Mode::WindDown: return "Get ready for bed";
    case Mode::Bedtime: return "Bedtime";
    case Mode::StayInBed: return "Stay in bed";
    case Mode::OkToGetUp: return "Good morning!";
    default: return "";
  }
}

void label(LGFX& lcd, const char* s, int x, int y, uint16_t color, textdatum_t datum, bool big = true) {
  lcd.setFont(big ? &fonts::FreeSansBold12pt7b : &fonts::FreeSans9pt7b);
  lcd.setTextSize(1);
  lcd.setTextDatum(datum);
  lcd.setTextColor(color);
  lcd.drawString(s, x, y);
}

// A temperature with a drawn degree ring (the FreeSans fonts are ASCII only).
// Right-aligned at x when right is true. Returns its left edge.
int temperature(LGFX& lcd, int tempF, int x, int y, uint16_t color, bool right, bool big = true) {
  char t[6];
  snprintf(t, sizeof t, "%d", tempF);
  lcd.setFont(big ? &fonts::FreeSansBold12pt7b : &fonts::FreeSans9pt7b);
  const int w = lcd.textWidth(t), ring = big ? 4 : 3;
  const int left = right ? x - w - ring * 2 - 2 : x;
  label(lcd, t, left, y, color, middle_left, big);
  lcd.drawCircle(left + w + ring + 1, y - (big ? 7 : 5), ring, color);
  return left;
}

// ---- Icons, drawn from shapes around a center point (about 30 px across) ----

void sunIcon(LGFX& lcd, int cx, int cy, uint16_t core, uint16_t rays) {
  for (int i = 0; i < 8; i++) {
    const float a = i * PI / 4;
    lcd.drawWideLine(cx + cos(a) * 10, cy + sin(a) * 10, cx + cos(a) * 15, cy + sin(a) * 15, 2.5f, rays);
  }
  lcd.fillCircle(cx, cy, 7, core);
}

void moonIcon(LGFX& lcd, int cx, int cy, int r, uint16_t color, uint16_t bg) {
  lcd.fillCircle(cx, cy, r, color);
  lcd.fillCircle(cx + r * 2 / 3, cy - r / 3, r * 4 / 5, bg);  // bite out a crescent
}

void sleepySunIcon(LGFX& lcd, int cx, int cy, uint16_t color) {
  lcd.fillArc(cx, cy + 6, 0, 10, 180, 360, color);
  lcd.drawWideLine(cx - 15, cy + 7, cx + 15, cy + 7, 2.5f, color);
}

void cloudShape(LGFX& lcd, int cx, int cy, uint16_t color) {
  lcd.fillCircle(cx - 6, cy + 2, 7, color);
  lcd.fillCircle(cx + 3, cy - 3, 9, color);
  lcd.fillCircle(cx + 11, cy + 3, 6, color);
  lcd.fillRoundRect(cx - 13, cy + 2, 30, 8, 4, color);
}

void weatherIcon(LGFX& lcd, const Weather& wx, int cx, int cy, const Palette& p) {
  const uint16_t sun = rgb(0xFFB400), moon = rgb(0xF6F0C0), cloud = rgb(0xDDE6F0), rain = rgb(0x5A9BE6);
  switch (wx.sky) {
    case Sky::Sun:
      if (wx.day) sunIcon(lcd, cx, cy, sun, sun);
      else moonIcon(lcd, cx, cy, 11, moon, p.bg);
      break;
    case Sky::PartlyCloudy:
      if (wx.day) lcd.fillCircle(cx - 5, cy - 5, 8, sun);
      else moonIcon(lcd, cx - 5, cy - 5, 8, moon, p.bg);
      cloudShape(lcd, cx + 2, cy + 3, cloud);
      break;
    case Sky::Fog:
      for (int i = 0; i < 4; i++) lcd.fillRoundRect(cx - 14 + (i & 1) * 4, cy - 10 + i * 6, 24, 3, 1, cloud);
      break;
    case Sky::Rain:
      cloudShape(lcd, cx, cy - 4, cloud);
      for (int i = 0; i < 3; i++) lcd.drawWideLine(cx - 8 + i * 8, cy + 8, cx - 11 + i * 8, cy + 14, 2.0f, rain);
      break;
    case Sky::Snow:
      cloudShape(lcd, cx, cy - 4, cloud);
      for (int i = 0; i < 3; i++) lcd.fillCircle(cx - 8 + i * 8, cy + 11 + (i & 1) * 3, 2, cloud);
      break;
    case Sky::Storm:
      cloudShape(lcd, cx, cy - 4, rgb(0xA8B0BC));
      lcd.fillTriangle(cx + 2, cy + 4, cx - 5, cy + 13, cx + 1, cy + 12, sun);
      lcd.fillTriangle(cx + 1, cy + 11, cx + 7, cy + 11, cx - 2, cy + 18, sun);
      break;
    default:
      cloudShape(lcd, cx, cy, cloud);
      break;
  }
}

void modeIcon(LGFX& lcd, Mode m, int cx, int cy, const Palette& p) {
  switch (m) {
    case Mode::WindDown:
    case Mode::Bedtime: moonIcon(lcd, cx, cy, 12, p.icon, p.bg); break;
    case Mode::StayInBed: sleepySunIcon(lcd, cx, cy, p.icon); break;
    case Mode::OkToGetUp: sunIcon(lcd, cx, cy, p.icon, rgb(0xF2C14E)); break;
    default: break;
  }
}

void bubble(LGFX& lcd, int x, int y, const Palette& p) {
  lcd.fillRoundRect(x, y, 64, 32, 8, p.label);
  lcd.fillRoundRect(x + 3, y + 3, 58, 26, 6, rgb(0xFFFFFF));
  lcd.fillTriangle(x + 10, y + 30, x + 22, y + 30, x + 10, y + 40, p.label);
  label(lcd, "HA!", x + 32, y + 17, rgb(0x1E2A3A), middle_center);
}

// ---- Motifs ----

// Hanging wisteria in the top-right corner, kept above the time.
void wisteria(LGFX& lcd, const Style& s, const Palette& p) {
  const int limit = timeTop(s) - 6;
  const uint16_t vine = rgb(0x3B2F4F), flower = rgb(0x7D68B0);
  lcd.drawWideLine(W - 150, 0, W - 30, 2, 2.5f, vine);
  const int xs[] = {W - 130, W - 92, W - 56};
  for (int k = 0; k < 3; k++) {
    for (int i = 0, y = 10, r = 6; y < limit && r > 1; i++, y += 10, r -= (i & 1))
      lcd.fillCircle(xs[k] + ((i & 1) ? -3 : 3), y, r, flower);
  }
}

void stars(LGFX& lcd, const Style& s, uint16_t color) {
  const int top = timeTop(s), bottom = top + s.font.height;
  static const int16_t pts[][2] = {{40, 64}, {150, 72}, {260, 62}, {370, 76}, {440, 66}, {90, 84},
                                   {30, 250}, {130, 262}, {220, 246}, {320, 258}, {420, 248}, {470, 236}};
  for (auto& pt : pts) {
    const int y = pt[1];
    if ((y > top - 4 && y < bottom + 4) || y < TOP_H + 2) continue;  // keep clear of the time
    lcd.fillRect(pt[0], y, 2, 2, color);
  }
}

// ---- The parts of the screen ----

void drawTopBar(LGFX& lcd, const Style& s, const FaceState& st, const Palette& p) {
  lcd.fillRect(0, 0, W, TOP_H, p.bg);
  const Mode m = st.mode.mode;
  if (s.look == Look::Ink && (m == Mode::Bedtime || m == Mode::WindDown)) wisteria(lcd, s, p);

  static const char* days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  const char* day = st.timeValid ? days[st.local.tm_wday] : "";
  const int midY = 30;
  int right = W;  // left edge of whatever sits on the right

  if (m == Mode::Day) {
    label(lcd, st.banner[0] ? st.banner : day, 18, midY, p.label, middle_left);
    if (st.wx.valid) {
      right = temperature(lcd, st.wx.tempF, W - 18, midY, p.label, true) - 8 - 32;
      weatherIcon(lcd, st.wx, right + 16, midY, p);
    }
  } else {
    modeIcon(lcd, m, 32, midY, p);
    // Good morning screen: the motion greeting, when there is one, replaces the label.
    const char* text = (m == Mode::OkToGetUp && st.banner[0]) ? st.banner : modeLabel(m);
    label(lcd, text, 56, midY, p.label, middle_left);
    // Weekday and temperature after the label, quieter, if they fit (the
    // wisteria takes the top-right corner in Night ink at night).
    lcd.setFont(&fonts::FreeSansBold12pt7b);
    const int x = 56 + lcd.textWidth(text) + 14;
    lcd.setFont(&fonts::FreeSans9pt7b);
    const int need = lcd.textWidth(day) + (st.wx.valid ? 50 : 0);
    const int limit = (s.look == Look::Ink && (m == Mode::Bedtime || m == Mode::WindDown)) ? W - 160 : W - 12;
    if (x + need < limit) {
      label(lcd, day, x, midY + 1, p.sub, middle_left, false);
      if (st.wx.valid) temperature(lcd, st.wx.tempF, x + lcd.textWidth(day) + 12, midY + 1, p.sub, false, false);
    }
  }
  if (st.talking) bubble(lcd, min(330, right - 72), 8, p);
}

void drawTime(LGFX& lcd, const Style& s, const FaceState& st, const Palette& p) {
  const int top = timeTop(s);
  lcd.fillRect(12, top, W - 24, s.font.height, p.bg);
  char t[6];
  if (st.timeValid) {
    const int h = st.local.tm_hour % 12;
    snprintf(t, sizeof t, "%d:%02d", h == 0 ? 12 : h, st.local.tm_min);
  } else {
    snprintf(t, sizeof t, "--:--");
  }
  const char* ampm = st.timeValid ? (st.local.tm_hour < 12 ? "AM" : "PM") : "";
  lcd.setFont(&fonts::FreeSansBold12pt7b);
  const int ampmW = *ampm ? lcd.textWidth(ampm) + 8 : 0;
  int x = (W - bigWidth(s.font, t, GAP) - ampmW) / 2;
  x = bigDraw(lcd, s.font, t, x, top, p.digit, GAP);
  if (*ampm) label(lcd, ampm, x + 8, top + s.font.height - 2, p.sub, bottom_left);
}

// Progress toward the wake time: a track, filled in the theme's way.
void drawTrack(LGFX& lcd, const Style& s, const FaceState& st, const Palette& p) {
  const bool ok = st.mode.mode == Mode::OkToGetUp;
  const float f = ok ? 1.0f : st.mode.progress;
  char when[8] = "";
  if (ok) {
    snprintf(when, sizeof when, s.look == Look::Space ? "Liftoff!" : "Go!");
  } else if (st.mode.wakeAt >= 0) {
    const int h = (st.mode.wakeAt / 60) % 12;
    snprintf(when, sizeof when, "%d:%02d", h == 0 ? 12 : h, st.mode.wakeAt % 60);
  }
  const int x0 = 24, x1 = 340, y = H - 24;
  const int fx = x0 + (int)((x1 - x0) * f);

  switch (s.look) {
    case Look::Ink:  // the checker strip fills toward the wake time
      lcd.fillRect(0, H - 22, W, 22, p.track);
      for (int x = 0; x < (ok ? W : fx); x += 11)
        for (int r = 0; r < 2; r++)
          lcd.fillRect(x, H - 22 + r * 11, 11, 11, ((x / 11 + r) & 1) ? p.accent : rgb(0x0C0F10));
      break;
    case Look::Friendly:  // a rounded track and a sun sliding along it
      lcd.fillRoundRect(x0, y - 7, x1 - x0, 14, 7, ok ? p.accent : p.track);
      if (!ok) {
        lcd.fillRoundRect(x0, y - 7, max(14, fx - x0), 14, 7, p.icon);
        lcd.fillCircle(fx, y, 13, p.bg);
        lcd.fillCircle(fx, y, 10, p.accent);
      }
      break;
    case Look::Space: {  // a rocket on a dotted path to a planet
      for (int x = x0; x < x1; x += 10) lcd.fillRect(x, y - 1, 4, 2, p.sub);
      lcd.fillCircle(x1 + 10, y, 9, rgb(0x6FB0FF));
      lcd.drawEllipse(x1 + 10, y, 16, 4, rgb(0xD8E4FF));
      const int rx = ok ? x1 - 14 : fx;
      lcd.fillTriangle(rx + 12, y, rx - 4, y - 7, rx - 4, y + 7, rgb(0xE8F0FF));   // body
      lcd.fillTriangle(rx - 4, y - 4, rx - 4, y + 4, rx - 12, y, p.accent);         // flame
      break;
    }
  }
  if (*when) label(lcd, when, x1 + 34, y - (s.look == Look::Ink ? 0 : 1), s.look == Look::Ink ? rgb(0xF6EEDB) : p.label, middle_left);
}

void drawBottom(LGFX& lcd, const Style& s, const FaceState& st, const Palette& p) {
  lcd.fillRect(0, H - BOTTOM_H, W, BOTTOM_H, p.bg);
  const Mode m = st.mode.mode;
  if (m == Mode::StayInBed || m == Mode::OkToGetUp) return drawTrack(lcd, s, st, p);
  switch (s.look) {
    case Look::Ink:  // the checker strip
      for (int x = 0; x < W; x += 11)
        for (int r = 0; r < 2; r++)
          lcd.fillRect(x, H - 22 + r * 11, 11, 11, ((x / 11 + r) & 1) ? p.accent : p.track);
      break;
    case Look::Space:  // the curve of a planet
      lcd.fillCircle(W / 2, H + 760, 780, p.track);
      break;
    case Look::Friendly:
      break;
  }
}

class VectorTheme : public Theme {
 public:
  explicit VectorTheme(const Style& s) : s_(s) {}

  void draw(LGFX& lcd, const FaceState& st, const FaceState* prev) override {
    const Palette& p = s_.forMode(st.mode.mode);
    const bool full = !prev || prev->mode.mode != st.mode.mode || prev->timeValid != st.timeValid;
    if (full) {
      lcd.fillScreen(p.bg);
      const Mode m = st.mode.mode;
      if (s_.look == Look::Space || (m != Mode::Day && m != Mode::OkToGetUp && s_.look != Look::Ink))
        stars(lcd, s_, p.sub);
    }
    const bool newMinute = !prev || prev->local.tm_min != st.local.tm_min || prev->local.tm_hour != st.local.tm_hour;
    const bool wxChanged = prev && (prev->wx.valid != st.wx.valid || prev->wx.tempF != st.wx.tempF ||
                                    prev->wx.sky != st.wx.sky || prev->wx.day != st.wx.day);
    if (full || prev->local.tm_wday != st.local.tm_wday || prev->talking != st.talking || wxChanged ||
        strcmp(prev->banner, st.banner) != 0)
      drawTopBar(lcd, s_, st, p);
    if (full || newMinute) drawTime(lcd, s_, st, p);
    if (full || newMinute || segments(*prev) != segments(st)) drawBottom(lcd, s_, st, p);
  }

  uint16_t gearColor(Mode m) const override { return s_.forMode(m).sub; }

 private:
  static int segments(const FaceState& st) { return (int)(st.mode.progress * 60); }
  const Style& s_;
};

}  // namespace

Theme& inkTheme() {
  static VectorTheme t(INK);
  return t;
}
Theme& friendlyTheme() {
  static VectorTheme t(FRIENDLY);
  return t;
}
Theme& spaceTheme() {
  static VectorTheme t(SPACE);
  return t;
}
