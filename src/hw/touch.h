#pragma once
#include <stdint.h>

bool touch_init();                     // call after Wire.begin()
bool touch_read(int16_t& x, int16_t& y);  // true while a finger is down
