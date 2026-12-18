#pragma once
#include <stdint.h>

// Bring up the QSPI panel + LVGL display driver. Returns false on panel failure.
bool display_init();
// 0..255 PWM duty on the backlight.
void display_set_backlight(uint8_t duty);
// Debug: redraw the whole screen and copy it (RGB565, panel byte order) into fb (LCD_W*LCD_H*2 bytes).
void display_capture(uint16_t* fb);
// Turn everything drawn by quarter turns (0..3, LVGL software rotation) so a screen can face a player's seat.
void display_set_rotation(uint8_t quarters);
// Map a raw touch point to screen coordinates under the current rotation.
void display_touch_map(int16_t& x, int16_t& y);
