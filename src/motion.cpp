#include "motion.h"

#include <Arduino.h>

#include "config.h"

namespace motion {

static bool was = false;       // the pin's level on the last pass
static uint32_t count = 0;
static uint32_t lastAt = 0;    // millis() of the last edge
static bool seen = false;

void begin() { pinMode(PIN_PIR, INPUT); }

bool poll() {
  const bool high = digitalRead(PIN_PIR) == HIGH;
  const bool edge = high && !was;
  was = high;
  if (!edge || millis() < MOTION_WARMUP_MS) return false;
  count++;
  lastAt = millis();
  seen = true;
  Serial.printf("Motion: #%u\n", (unsigned)count);
  return true;
}

uint32_t events() { return count; }

int32_t secondsSince() { return seen ? (int32_t)((millis() - lastAt) / 1000) : -1; }

}  // namespace motion
