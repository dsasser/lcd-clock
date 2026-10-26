// I2C scan: lists every device answering on the bus, first with the clock's
// pins (SDA IO32, SCL IO25), then with them swapped to catch crossed wires.
// Build and flash with: pio run -e i2c-scan -t upload, then read serial.
// A DS3231 answers at 0x68; many modules also carry an EEPROM at 0x57.

#include <Arduino.h>
#include <Wire.h>

#include "config.h"

static int scan(int sda, int scl) {
  Wire.end();
  Wire.begin(sda, scl, 100000);
  int found = 0;
  Serial.printf("SDA IO%d, SCL IO%d:", sda, scl);
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf(" 0x%02X", addr);
      found++;
    }
  }
  Serial.println(found ? "" : " nothing");
  return found;
}

static void report() {
  // Idle I2C lines sit HIGH (pulled up). LOW at rest means a short or no pull-up power.
  pinMode(PIN_I2C_SDA, INPUT);
  pinMode(PIN_I2C_SCL, INPUT);
  delay(5);
  Serial.printf("Idle levels: IO%d=%d IO%d=%d (both should be 1)\n", PIN_I2C_SDA,
                digitalRead(PIN_I2C_SDA), PIN_I2C_SCL, digitalRead(PIN_I2C_SCL));
  scan(PIN_I2C_SDA, PIN_I2C_SCL);
  scan(PIN_I2C_SCL, PIN_I2C_SDA);
  Serial.println("---");
}

void setup() {
  Serial.begin(115200);
  delay(500);
}

void loop() {
  report();
  delay(3000);
}
