// DRV2605 haptic driver: minimal register-level control, internal-trigger library effects.
#include "haptic.h"
#include <Arduino.h>
#include <Wire.h>
#include "board.h"

static bool s_ok = false;
static uint8_t s_level = 2;

static void wr(uint8_t reg, uint8_t v) {
  Wire.beginTransmission(DRV2605_ADDR);
  Wire.write(reg); Wire.write(v);
  Wire.endTransmission();
}
static int rd(uint8_t reg) {
  Wire.beginTransmission(DRV2605_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return -1;
  if (Wire.requestFrom((int)DRV2605_ADDR, 1) != 1) return -1;
  return Wire.read();
}

bool haptic_init() {
  if (rd(0x00) < 0) return false;
  wr(0x01, 0x00);   // MODE: internal trigger, out of standby
  wr(0x02, 0x00);   // RTP input
  wr(0x0D, 0x00); wr(0x0E, 0x00); wr(0x0F, 0x00); wr(0x10, 0x00);  // overdrive/sustain/brake offsets
  wr(0x13, 0x64);   // audio max
  wr(0x03, 0x01);   // library 1 (ERM)
  int fb = rd(0x1A); if (fb >= 0) wr(0x1A, fb & 0x7F);    // ERM mode
  int c3 = rd(0x1D); if (c3 >= 0) wr(0x1D, c3 | 0x20);    // ERM open loop
  s_ok = true;
  return true;
}

void haptic_set_level(uint8_t level) { s_level = level > 3 ? 3 : level; }

void haptic(Buzz b) {
  if (!s_ok || s_level == 0) return;
  // DRV2605 library effect ids: 1/2/3 strong click 100/60/30%, 4/5/6 sharp click, 7/8/9 soft bump, 10/11 double click,
  // 12 triple click.
  static const uint8_t tick[4]  = {0, 3, 2, 1};
  static const uint8_t press[4] = {0, 6, 5, 4};
  static const uint8_t lng[4]   = {0, 9, 8, 7};
  static const uint8_t edge[4]  = {0, 11, 11, 10};
  uint8_t e;
  switch (b) {
    case Buzz::Tick:  e = tick[s_level]; break;
    case Buzz::Press: e = press[s_level]; break;
    case Buzz::Long:  e = lng[s_level]; break;
    case Buzz::Edge:  e = edge[s_level]; break;
    default:          e = 12; break;
  }
  Wire.beginTransmission(DRV2605_ADDR);
  Wire.write(0x04); Wire.write(e); Wire.write(0);   // WAVESEQ1, WAVESEQ2=end (auto-increment)
  Wire.endTransmission();
  wr(0x0C, 0x01);   // GO
}

int haptic_status() { return rd(0x00); }
