#pragma once
// Big time digits from a real font, as one-color run-length bitmaps made by
// tools/make-digits.py (include/fonts/digits_*.h). Only "0123456789:-", which
// is all the time needs, so a 120 px font costs a few KB of flash.

#include <stdint.h>

#include "display.h"

struct BigGlyph {
  uint32_t offset;  // into the font's DATA
  uint8_t w, h;     // the bitmap
  uint8_t top;      // rows below the font's top line
  uint8_t cell;     // width it takes up: digits share one, so the time doesn't jiggle
};

struct BigFont {
  const BigGlyph* glyphs;  // in the order "0123456789:-"
  const uint8_t* data;     // run lengths, off/on alternating, starting with off
  uint8_t height;
};

inline const BigGlyph* bigGlyph(const BigFont& f, char c) {
  if (c >= '0' && c <= '9') return &f.glyphs[c - '0'];
  if (c == ':') return &f.glyphs[10];
  if (c == '-') return &f.glyphs[11];
  return nullptr;
}

inline int bigWidth(const BigFont& f, const char* s, int gap) {
  int w = 0;
  for (const char* p = s; *p; p++) {
    const BigGlyph* g = bigGlyph(f, *p);
    if (g) w += g->cell + (p[1] ? gap : 0);
  }
  return w;
}

// Draws s with its top-left corner at (x, y), in one color, over whatever is
// there (erase the area first). Returns the x after the last character.
inline int bigDraw(LGFX& lcd, const BigFont& f, const char* s, int x, int y, uint16_t color, int gap) {
  for (const char* p = s; *p; p++) {
    const BigGlyph* g = bigGlyph(f, *p);
    if (!g) continue;
    const int gx = x + (g->cell - g->w) / 2, gy = y + g->top;
    const uint8_t* run = f.data + g->offset;
    const int total = g->w * g->h;
    int i = 0;
    bool on = false;
    while (i < total) {
      int n = *run++;
      if (on) {
        // An "on" run can wrap past the end of a row: draw it a row at a time.
        int j = i;
        while (n > 0) {
          const int row = j / g->w, col = j % g->w, span = min(n, g->w - col);
          lcd.drawFastHLine(gx + col, gy + row, span, color);
          j += span;
          n -= span;
        }
        i = j;
      } else {
        i += n;
      }
      on = !on;
    }
    x += g->cell + (p[1] ? gap : 0);
  }
  return x;
}
