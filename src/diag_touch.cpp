// Touch calibration for the XPT2046 resistive panel, in the clock's landscape
// rotation. Build and flash with: pio run -e touch-cal -t upload
//
// 1. Tap the tip of each corner marker as it appears (fingernail or stylus).
// 2. The 8 calibration values print over serial as a C array. They go in
//    include/config.h as TOUCH_CAL.
// 3. Test mode: every touch draws a dot and prints x,y. Dots should land
//    right under your fingernail, including near the edges and corners.

#include <Arduino.h>

#include "config.h"
#include "display.h"

static LGFX lcd;
constexpr uint16_t BG = TFT_BLACK, FG = TFT_WHITE, ACCENT = TFT_YELLOW;  // uint16_t = RGB565

void setup() {
  Serial.begin(115200);
  lcd.init();
  lcd.setRotation(ROTATION);  // same as the clock
  lcd.setBrightness(BRIGHTNESS);
  lcd.fillScreen(BG);

  lcd.setTextDatum(middle_center);
  lcd.setTextColor(FG);
  lcd.setFont(&fonts::FreeSans12pt7b);
  lcd.drawString("Tap the tip of each corner arrow", 240, 140);
  lcd.drawString("(fingernail or stylus)", 240, 175);
  delay(2500);

  uint16_t cal[8];
  lcd.calibrateTouch(cal, ACCENT, BG, 30);

  Serial.print("TOUCH_CAL = {");
  for (int i = 0; i < 8; i++) Serial.printf("%u%s", cal[i], i < 7 ? ", " : "};\n");

  lcd.fillScreen(BG);
  lcd.setTextColor(FG);
  lcd.drawString("Test: touch anywhere", 240, 20);
  lcd.drawRect(0, 0, 480, 320, FG);  // edges, to check touches near them
}

void loop() {
  int32_t x, y;
  if (lcd.getTouch(&x, &y)) {
    lcd.fillCircle(x, y, 4, ACCENT);
    Serial.printf("touch %ld,%ld\n", (long)x, (long)y);
    delay(30);
  }
}
