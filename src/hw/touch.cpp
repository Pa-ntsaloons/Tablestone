// CST816-class capacitive touch over I2C (polled; auto-sleep disabled so polling is always valid).
#include "touch.h"
#include <Arduino.h>
#include <Wire.h>
#include "board.h"

static bool s_ok = false;

static bool wr(uint8_t reg, uint8_t v) {
  Wire.beginTransmission(TOUCH_ADDR);
  Wire.write(reg); Wire.write(v);
  return Wire.endTransmission() == 0;
}

bool touch_init() {
  pinMode(PIN_TOUCH_INT, INPUT_PULLUP);
  pinMode(PIN_TOUCH_RST, OUTPUT);
  digitalWrite(PIN_TOUCH_RST, LOW);  delay(10);
  digitalWrite(PIN_TOUCH_RST, HIGH); delay(60);
  s_ok = wr(0x00, 0x00);   // normal mode
  wr(0xFE, 0x01);          // disable auto sleep
  return s_ok;
}

bool touch_read(int16_t& x, int16_t& y) {
  if (!s_ok) return false;
  uint8_t d[7];
  Wire.beginTransmission(TOUCH_ADDR);
  Wire.write(0x00);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)TOUCH_ADDR, 7) != 7) return false;
  for (int i = 0; i < 7; i++) d[i] = Wire.read();
  if ((d[2] & 0x0F) == 0) return false;
  x = ((d[3] & 0x0F) << 8) | d[4];
  y = ((d[5] & 0x0F) << 8) | d[6];
  if (x >= 360) x = 359;
  if (y >= 360) y = 359;
  return true;
}
