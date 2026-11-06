// Color diagnostic: cycles through panel settings so you can see which one
// shows true colors. Build and flash with:  pio run -e color-diag -t upload
// Then flash the clock back with:            pio run -e e32r40t -t upload
//
// Each screen shows a big letter and its settings, then four bars labeled
// RED, GREEN, BLUE, WHITE on a black background. Note the letter where every
// bar matches its label and the background is black.

#include <Arduino.h>

#include "display.h"

static LGFX lcd;

struct Variant {
  char letter;
  int depth;       // bits per pixel sent: 16 = RGB565, 24 = RGB888 (panel in 18-bit mode)
  bool invert;     // invert display colors
  bool bgr;        // rgb_order (red/blue order)
  uint32_t freq;   // SPI write clock
};

static const Variant VARIANTS[] = {
    {'A', 16, false, false, 40000000},  // current clock settings
    {'B', 16, true, false, 40000000},
    {'C', 16, false, true, 40000000},
    {'D', 16, true, true, 40000000},
    {'E', 24, false, false, 40000000},
    {'F', 24, true, false, 40000000},
    {'G', 24, false, true, 40000000},
    {'H', 24, true, true, 40000000},
    {'I', 16, false, false, 20000000},
    {'J', 16, false, false, 10000000},
};

static void apply(const Variant& v) {
  auto bc = lcd.bus().config();
  bc.freq_write = v.freq;
  lcd.bus().config(bc);
  auto pc = lcd.panel().config();
  pc.invert = v.invert;
  pc.rgb_order = v.bgr;
  lcd.panel().config(pc);
  lcd.init();
  lcd.setRotation(3);  // ROTATION in config.h; this target doesn't include it
  lcd.setColorDepth(v.depth);
  lcd.setBrightness(200);
}

static void drawScreen(const Variant& v) {
  const int W = 480, H = 320;
  lcd.fillScreen(TFT_BLACK);

  char info[64];
  snprintf(info, sizeof info, "%d-bit  invert=%s  bgr=%s  %lu MHz", v.depth,
           v.invert ? "on" : "off", v.bgr ? "on" : "off", (unsigned long)(v.freq / 1000000));
  lcd.setTextDatum(middle_left);
  lcd.setTextColor(TFT_WHITE);
  lcd.setFont(&fonts::FreeSansBold24pt7b);
  char big[2] = {v.letter, 0};
  lcd.drawString(big, 20, 36);
  lcd.setFont(&fonts::FreeSans12pt7b);
  lcd.drawString(info, 80, 36);

  const struct { uint16_t c; const char* name; } bars[] = {  // uint16_t = RGB565
      {TFT_RED, "RED"}, {TFT_GREEN, "GREEN"}, {TFT_BLUE, "BLUE"}, {TFT_WHITE, "WHITE"}};
  const int top = 80, barW = W / 4;
  lcd.setFont(&fonts::FreeSansBold12pt7b);
  lcd.setTextDatum(middle_center);
  for (int i = 0; i < 4; i++) {
    lcd.fillRect(i * barW + 6, top, barW - 12, 170, bars[i].c);
    lcd.setTextColor(TFT_WHITE);
    lcd.drawString(bars[i].name, i * barW + barW / 2, top + 195);  // label under the bar, on black
  }
  lcd.setFont(&fonts::Font2);
  lcd.setTextColor(TFT_WHITE);
  lcd.drawString("background should be black", W / 2, H - 14);
}

void setup() {
  pinMode(4, OUTPUT);
  digitalWrite(4, HIGH);  // amp off
  Serial.begin(115200);
}

void loop() {
  for (const auto& v : VARIANTS) {
    apply(v);
    drawScreen(v);
    Serial.printf("Showing %c\n", v.letter);
    delay(5000);
  }
}
