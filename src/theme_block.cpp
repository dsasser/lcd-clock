// Block world: a Minecraft-style face. Everything is drawn from squares, so it
// looks exactly as designed at any size: pixel digits from a 5x7 grid, pixel
// icons from an 8x8 grid, labels in the built-in 6x8 pixel font (Font0).
//
// Screen layout (landscape, 480 x 320):
//   y   0 ..  51   top bar: mode icon + label on the left, weekday on the right
//   y  94 .. 213   the time: 112 px tall digits + an 8 px drop shadow
//   y 256 .. 319   bottom strip: grass by day, dark ground at night, XP bar
//                  while "stay in bed" counts down to the wake time

#include <Arduino.h>

#include "face.h"

namespace {

constexpr int W = 480, H = 320;

// Colors as 0xRRGGBB, converted to the panel's 16-bit RGB565. Keep them
// uint16_t: LovyanGFX treats a uint32_t color as 24-bit, which shifts every
// channel (red shows as green).
constexpr uint16_t rgb(uint32_t c) {
  return ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F);
}

struct Palette {
  uint16_t bg, digit, shadow, label, dim;
  bool digitShadow;  // the blocky drop shadow behind the digits
};

// One palette per mode, from the Block world mockup. Night palettes use bright,
// near-full colors on a near-black background, and the backlight does the
// dimming: on this TN panel, mid-tones wash out first when viewed at an angle,
// while colors near full intensity stay readable.
const Palette& paletteFor(Mode m) {
  static const Palette day{rgb(0x7EC0EE), rgb(0xFFFFFF), rgb(0x2B4A66), rgb(0xFFFFFF), rgb(0x2B4A66), true};
  static const Palette wind{rgb(0x14122C), rgb(0xD0C8FF), rgb(0x000000), rgb(0xE0C8FF), rgb(0x8C86C8), false};
  static const Palette night{rgb(0x070A16), rgb(0xB4BEFF), rgb(0x000000), rgb(0xC8C2FF), rgb(0x8890D8), false};
  static const Palette stay{rgb(0x120C1E), rgb(0xE8B8FF), rgb(0x000000), rgb(0xFF9A55), rgb(0xA090C0), false};
  static const Palette ok{rgb(0xFFCF70), rgb(0xFFFFFF), rgb(0xB5651D), rgb(0x1F6B1F), rgb(0x7A4A10), true};
  switch (m) {
    case Mode::WindDown: return wind;
    case Mode::Bedtime: return night;
    case Mode::StayInBed: return stay;
    case Mode::OkToGetUp: return ok;
    default: return day;
  }
}

// ---- Pixel digits: 5 columns x 7 rows, one byte per row, bit 4 = left column.
const uint8_t DIGITS[10][7] = {
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // 0
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},  // 1
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},  // 2
    {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E},  // 3
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},  // 4
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},  // 5
    {0x0E, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x0E},  // 6
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},  // 7
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},  // 8
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E},  // 9
};
const uint8_t DASH[7] = {0, 0, 0, 0x1F, 0, 0, 0};

constexpr int PX = 16;                  // one digit "pixel" = 16 x 16 screen pixels
constexpr int DIGIT_W = 5 * PX, DIGIT_H = 7 * PX, COLON_W = PX, GAP = PX;
constexpr int SHADOW = PX / 2;          // drop shadow offset
constexpr int TIME_Y = 94;
constexpr int AMPM_SIZE = 3;            // Font0 scale for AM/PM (18 x 24 px per letter)

int glyphWidth(char c) { return c == ':' ? COLON_W : DIGIT_W; }

int textWidth(const char* s) {
  int w = 0;
  for (const char* p = s; *p; p++) w += glyphWidth(*p) + (p[1] ? GAP : 0);
  return w;
}

void drawGlyph(LGFX& lcd, char c, int x, int y, uint16_t color) {
  if (c == ':') {  // two square dots, on rows 2 and 4
    lcd.fillRect(x, y + 2 * PX, PX, PX, color);
    lcd.fillRect(x, y + 4 * PX, PX, PX, color);
    return;
  }
  const uint8_t* rows = (c == '-') ? DASH : DIGITS[c - '0'];
  for (int r = 0; r < 7; r++)
    for (int col = 0; col < 5; col++)
      if (rows[r] & (0x10 >> col)) lcd.fillRect(x + col * PX, y + r * PX, PX, PX, color);
}

// ---- Pixel icons: 8 x 8, one byte per row, bit 7 = left column.
const uint8_t MOON[8] = {0x38, 0x60, 0xC0, 0xC0, 0xC0, 0xC0, 0x60, 0x38};
const uint8_t SUN[8] = {0x18, 0x42, 0x3C, 0xBD, 0xBD, 0x3C, 0x42, 0x18};
const uint8_t SLEEPY_SUN[8] = {0x00, 0x18, 0x42, 0x3C, 0xBD, 0x3C, 0x00, 0x00};
const uint8_t HORIZON[8] = {0, 0, 0, 0, 0, 0, 0xFF, 0};

// Weather icons: a cloud, plus an accent drawn over it in a second color.
const uint8_t CLOUD[8] = {0x00, 0x00, 0x0C, 0x6E, 0xFF, 0xFF, 0x7E, 0x00};
const uint8_t CLOUD_HIGH[8] = {0x0C, 0x6E, 0xFF, 0xFF, 0x7E, 0x00, 0x00, 0x00};  // room for rain below
const uint8_t CLOUD_LOW[8] = {0x00, 0x00, 0x00, 0x00, 0x0C, 0x3E, 0x7F, 0x7F};   // over the sun's corner
const uint8_t RAIN[8] = {0, 0, 0, 0, 0, 0x92, 0x49, 0x24};
const uint8_t SNOW[8] = {0, 0, 0, 0, 0, 0x44, 0x11, 0x44};
const uint8_t BOLT[8] = {0, 0, 0, 0, 0x0C, 0x18, 0x0C, 0x18};
const uint8_t FOG[8] = {0, 0xFC, 0, 0x3F, 0, 0xFC, 0, 0x3F};
const uint8_t DEGREE[8] = {0xE0, 0xA0, 0xE0, 0, 0, 0, 0, 0};  // 3 x 3 ring

void drawIcon(LGFX& lcd, const uint8_t* rows, int x, int y, int scale, uint16_t color) {
  for (int r = 0; r < 8; r++)
    for (int c = 0; c < 8; c++)
      if (rows[r] & (0x80 >> c)) lcd.fillRect(x + c * scale, y + r * scale, scale, scale, color);
}

// Font0 is the classic 6x8 pixel font; scaled by a whole number it stays crisp.
void pixelText(LGFX& lcd, const char* s, int x, int y, int size, uint16_t color,
               textdatum_t datum, int shadowOffset = 0, uint16_t shadow = 0) {
  lcd.setFont(&fonts::Font0);
  lcd.setTextSize(size);
  lcd.setTextDatum(datum);
  if (shadowOffset) {
    lcd.setTextColor(shadow);
    lcd.drawString(s, x + shadowOffset, y + shadowOffset);
  }
  lcd.setTextColor(color);
  lcd.drawString(s, x, y);
}

void formatTime(const FaceState& s, char* out, size_t n) {
  if (!s.timeValid) {
    snprintf(out, n, "--:--");
    return;
  }
  int h = s.local.tm_hour % 12;
  snprintf(out, n, "%d:%02d", h == 0 ? 12 : h, s.local.tm_min);
}

void weekday(const FaceState& s, char* out, size_t n) {
  static const char* names[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
  snprintf(out, n, "%s", s.timeValid ? names[s.local.tm_wday] : "");
}

// ---- The parts of the screen ----

void drawStars(LGFX& lcd, const Palette& p) {
  static const int16_t stars[][2] = {{120, 70}, {300, 62}, {410, 76}, {60, 230}, {440, 226}, {200, 238}};  // clear of the top bar and digits
  for (auto& st : stars) lcd.fillRect(st[0], st[1], 4, 4, p.dim);
}

// A pixel speech bubble saying "HA!" while a joke plays.
void drawBubble(LGFX& lcd, int x, int y) {
  const uint16_t white = rgb(0xFFFFFF), ink = rgb(0x1E2A3A);
  lcd.fillRect(x, y, 64, 30, ink);             // outline
  lcd.fillRect(x + 3, y + 3, 58, 24, white);
  lcd.fillRect(x + 10, y + 30, 9, 6, ink);     // the tail
  lcd.fillRect(x + 13, y + 27, 3, 6, white);
  pixelText(lcd, "HA!", x + 32, y + 15, 2, ink, middle_center);
}

// Icon and temperature, right-aligned in the top bar. Returns the left edge of
// what it drew (so the joke bubble can sit beside it), or W if nothing.
int drawWeather(LGFX& lcd, const Weather& wx, const Palette& p) {
  if (!wx.valid) return W;
  constexpr int SCALE = 4, ICON_Y = 12, SH = 3;  // icon pixels, drop shadow offset
  char temp[6];
  snprintf(temp, sizeof temp, "%d", wx.tempF);
  const int degX = W - 16 - 9;                       // the 3 x 3 ring at scale 3
  const int textRight = degX - 3;
  const int textLeft = textRight - (int)strlen(temp) * 6 * 3;
  const int iconX = textLeft - 8 - 8 * SCALE;

  // The icon: a base shape and an accent, each with the label's drop shadow.
  const uint16_t white = rgb(0xFFFFFF), sun = rgb(0xFFF36B), blue = rgb(0x3A7BD5), grey = rgb(0xD8DEE6);
  const uint16_t moon = rgb(0xF6F0C0);
  // After sunset, clear skies get the moon (the Day screen runs into the evening).
  const uint8_t* clearIcon = wx.day ? SUN : MOON;
  const uint16_t clearColor = wx.day ? sun : moon;
  const uint8_t* base = CLOUD;
  const uint8_t* accent = nullptr;
  uint16_t baseColor = white, accentColor = white;
  switch (wx.sky) {
    case Sky::Sun: base = clearIcon; baseColor = clearColor; break;
    case Sky::PartlyCloudy: base = clearIcon; baseColor = clearColor; accent = CLOUD_LOW; break;
    case Sky::Cloud: break;
    case Sky::Fog: base = FOG; baseColor = grey; break;
    case Sky::Rain: base = CLOUD_HIGH; accent = RAIN; accentColor = blue; break;
    case Sky::Snow: base = CLOUD_HIGH; accent = SNOW; break;
    case Sky::Storm: base = CLOUD_HIGH; baseColor = grey; accent = BOLT; accentColor = sun; break;
  }
  drawIcon(lcd, base, iconX + SH, ICON_Y + SH, SCALE, p.shadow);
  if (accent) drawIcon(lcd, accent, iconX + SH, ICON_Y + SH, SCALE, p.shadow);
  drawIcon(lcd, base, iconX, ICON_Y, SCALE, baseColor);
  if (accent) drawIcon(lcd, accent, iconX, ICON_Y, SCALE, accentColor);

  pixelText(lcd, temp, textRight, 28, 3, p.label, middle_right, SH, p.shadow);
  drawIcon(lcd, DEGREE, degX + SH, 16 + SH, 3, p.shadow);
  drawIcon(lcd, DEGREE, degX, 16, 3, p.label);
  return iconX;
}

void drawTopBar(LGFX& lcd, const FaceState& s, const Palette& p) {
  lcd.fillRect(0, 0, W, 52, p.bg);
  // Weather on the right of the Day and Good morning screens; the joke bubble
  // sits just left of it.
  const bool showWeather = s.mode.mode == Mode::Day || s.mode.mode == Mode::OkToGetUp;
  const int wxLeft = showWeather ? drawWeather(lcd, s.wx, p) : W;
  if (s.talking) drawBubble(lcd, min(330, wxLeft - 72), 6);
  char day[4];
  weekday(s, day, sizeof day);
  const int midY = 28;
  switch (s.mode.mode) {
    case Mode::Day:
      if (s.banner[0]) {
        // Pixel text, uppercase like the rest of the face; smaller if it
        // won't fit beside the weather.
        char up[sizeof s.banner];
        for (size_t i = 0; i < sizeof up; i++) up[i] = toupper(s.banner[i]);
        const int room = wxLeft - 16 - 12;
        const int size = (int)strlen(up) * 18 <= room ? 3 : 2;
        pixelText(lcd, up, 16, midY, size, p.label, middle_left, size, p.shadow);
      } else {
        pixelText(lcd, day, 16, midY, 3, p.label, middle_left, 3, p.shadow);
      }
      return;
    case Mode::WindDown:
      drawIcon(lcd, MOON, 16, 12, 4, p.label);
      pixelText(lcd, "Get ready for bed", 56, midY, 3, p.label, middle_left);
      break;
    case Mode::Bedtime:
      drawIcon(lcd, MOON, 16, 12, 4, rgb(0xB9B4F0));
      pixelText(lcd, "Bedtime", 56, midY, 3, p.label, middle_left);
      break;
    case Mode::StayInBed:
      drawIcon(lcd, SLEEPY_SUN, 16, 12, 4, rgb(0xF08A4B));
      drawIcon(lcd, HORIZON, 16, 12, 4, rgb(0x8A5A3A));
      pixelText(lcd, "Stay in bed", 56, midY, 3, p.label, middle_left);
      break;
    case Mode::OkToGetUp:
      drawIcon(lcd, SUN, 16, 12, 4, rgb(0xFFF36B));
      pixelText(lcd, s.banner[0] ? s.banner : "Good morning!", 56, midY, 3, p.label, middle_left);  // or the motion greeting
      if (s.wx.valid) return;  // the weather takes the weekday's place
      break;
  }
  pixelText(lcd, day, W - 16, midY, 3, p.dim, middle_right);
}

// Erases the time area and draws the digits and AM/PM, centered as a group.
void drawTimeBand(LGFX& lcd, const FaceState& s, const Palette& p) {
  lcd.fillRect(0, TIME_Y, W, DIGIT_H + SHADOW, p.bg);
  char t[6];
  formatTime(s, t, sizeof t);
  const char* ampm = s.timeValid ? (s.local.tm_hour < 12 ? "AM" : "PM") : "";
  const int ampmW = s.timeValid ? 2 * 6 * AMPM_SIZE : 0;
  const int total = textWidth(t) + (ampmW ? 12 + ampmW : 0);
  int x = (W - total) / 2;
  for (const char* c = t; *c; c++) {
    if (p.digitShadow) drawGlyph(lcd, *c, x + SHADOW, TIME_Y + SHADOW, p.shadow);
    drawGlyph(lcd, *c, x, TIME_Y, p.digit);
    x += glyphWidth(*c) + GAP;
  }
  if (ampmW) {
    pixelText(lcd, ampm, x - GAP + 12, TIME_Y + DIGIT_H, AMPM_SIZE, p.digit, bottom_left,
              p.digitShadow ? 3 : 0, p.shadow);
  }
}

// Segmented green bar, like Minecraft's experience bar.
constexpr int XP_SEGMENTS = 18;

void drawBottom(LGFX& lcd, const FaceState& s, const Palette& p) {
  const int top = 256;
  lcd.fillRect(0, top, W, H - top, p.bg);
  switch (s.mode.mode) {
    case Mode::Day:
      lcd.fillRect(0, 264, W, 8, rgb(0x7CC24A));   // grass top
      lcd.fillRect(0, 272, W, 28, rgb(0x5D9C3A));  // grass
      lcd.fillRect(0, 300, W, 20, rgb(0x8B5A2B));  // dirt
      return;
    case Mode::WindDown:
    case Mode::Bedtime:
      lcd.fillRect(0, 264, W, 8, rgb(0x1C2A1A));
      lcd.fillRect(0, 272, W, 48, rgb(0x121A12));
      return;
    default:
      break;
  }

  // StayInBed / OkToGetUp: the XP bar.
  const uint16_t green = rgb(0x7FDC2B), black = 0x0000;
  char label[16];
  if (s.mode.mode == Mode::OkToGetUp) {
    snprintf(label, sizeof label, "LEVEL UP!");
  } else if (s.mode.wakeAt >= 0) {
    int h = (s.mode.wakeAt / 60) % 12;
    snprintf(label, sizeof label, "%d:%02d", h == 0 ? 12 : h, s.mode.wakeAt % 60);
  } else {
    label[0] = '\0';  // held from the settings page: no wake time to show
  }
  // Outlined label: black copies one step out in each direction, then green.
  for (int dx = -2; dx <= 2; dx += 2)
    for (int dy = -2; dy <= 2; dy += 2)
      if (dx || dy) pixelText(lcd, label, W / 2 + dx, 276 + dy, 2, black, middle_center);
  pixelText(lcd, label, W / 2, 276, 2, green, middle_center);

  const int barX = 30, barY = 292, barW = 420, barH = 16;
  lcd.fillRect(barX, barY, barW, barH, black);
  const int inner = barW - 4;
  const int filled = (int)(s.mode.progress * XP_SEGMENTS + 0.0001f);
  for (int i = 0; i < XP_SEGMENTS; i++) {
    int x0 = barX + 2 + i * inner / XP_SEGMENTS;
    int x1 = barX + 2 + (i + 1) * inner / XP_SEGMENTS - 2;  // 2 px black gap between segments
    lcd.fillRect(x0, barY + 2, x1 - x0, barH - 4, i < filled ? green : rgb(0x22300F));
  }
}

class BlockTheme : public Theme {
 public:
  void draw(LGFX& lcd, const FaceState& s, const FaceState* prev) override {
    const Palette& p = paletteFor(s.mode.mode);
    const bool full = !prev || prev->mode.mode != s.mode.mode || prev->timeValid != s.timeValid;
    if (full) {
      lcd.fillScreen(p.bg);
      if (s.mode.mode == Mode::Bedtime || s.mode.mode == Mode::WindDown) drawStars(lcd, p);
    }
    const bool newMinute = !prev || prev->local.tm_min != s.local.tm_min ||
                           prev->local.tm_hour != s.local.tm_hour;
    if (full || prev->local.tm_wday != s.local.tm_wday || prev->talking != s.talking || weatherChanged(*prev, s) ||
        strcmp(prev->banner, s.banner) != 0)
      drawTopBar(lcd, s, p);
    if (full || newMinute) drawTimeBand(lcd, s, p);
    if (full || newMinute || xpSegments(*prev) != xpSegments(s)) drawBottom(lcd, s, p);
  }

 private:
  static int xpSegments(const FaceState& s) { return (int)(s.mode.progress * XP_SEGMENTS); }
  static bool weatherChanged(const FaceState& a, const FaceState& b) {
    return a.wx.valid != b.wx.valid || a.wx.tempF != b.wx.tempF || a.wx.sky != b.wx.sky || a.wx.day != b.wx.day;
  }
};

}  // namespace

Theme& blockTheme() {
  static BlockTheme theme;
  return theme;
}
