#pragma once
#include <stdint.h>

void knob_init();
// Detents since last call: +N clockwise, -N counter-clockwise.
int knob_take();
