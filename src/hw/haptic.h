#pragma once
#include <stdint.h>

enum class Buzz : uint8_t { Tick, Edge, Press, Long, Alert };

bool haptic_init();             // call after Wire.begin()
void haptic_set_level(uint8_t level);  // 0 off, 1 light, 2 medium, 3 strong
void haptic(Buzz b);
int haptic_status();             // DRV2605 STATUS register (or -1)
