#include "power.h"
#include <Arduino.h>
#include "board.h"

static float s_mv = 0;

static uint16_t readMv() {
  uint32_t acc = 0;
  for (int i = 0; i < 8; i++) acc += analogReadMilliVolts(PIN_BAT_ADC);
  return (uint16_t)(acc / 8 * 2);   // 1:2 divider
}

void power_init() {
  analogReadResolution(12);
  s_mv = readMv();
}

void power_update() { s_mv = s_mv * 0.8f + readMv() * 0.2f; }
uint16_t power_mv() { return (uint16_t)s_mv; }
bool power_external() { return s_mv > 4250; }

uint8_t power_pct() {
  // Rough Li-ion discharge curve.
  static const uint16_t mv[]  = {3300, 3500, 3600, 3700, 3750, 3800, 3900, 4000, 4100, 4180};
  static const uint8_t  pct[] = {0,    5,    10,   25,   35,   50,   65,   80,   92,   100};
  uint16_t v = (uint16_t)s_mv;
  if (v <= mv[0]) return 0;
  for (int i = 1; i < 10; i++)
    if (v <= mv[i]) return pct[i - 1] + (pct[i] - pct[i - 1]) * (v - mv[i - 1]) / (mv[i] - mv[i - 1]);
  return 100;
}
