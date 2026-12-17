#pragma once
#include <stdint.h>

// Bring up the QSPI panel + LVGL display driver. Returns false on panel failure.
bool display_init();
// 0..255 PWM duty on the backlight.
void display_set_backlight(uint8_t duty);
// Debug: redraw the whole screen and copy it (RGB565, panel byte order) into fb (LCD_W*LCD_H*2 bytes).
void display_capture(uint16_t* fb);
