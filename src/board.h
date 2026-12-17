// Waveshare ESP32-S3 Knob Touch LCD 1.8 — pin map (from the vendor demo sources)
#pragma once

#define LCD_W 360
#define LCD_H 360

// QSPI LCD (ST77916-class, driven through the SH8601-style QSPI protocol)
#define PIN_LCD_CS    14
#define PIN_LCD_CLK   13
#define PIN_LCD_D0    15
#define PIN_LCD_D1    16
#define PIN_LCD_D2    17
#define PIN_LCD_D3    18
#define PIN_LCD_RST   21
#define PIN_LCD_BL    47
#define LCD_PCLK_HZ   (40 * 1000 * 1000)

// Shared I2C bus: CST816 touch (0x15) + DRV2605 haptics (0x5A)
#define PIN_I2C_SDA   11
#define PIN_I2C_SCL   12
#define I2C_HZ        400000
#define TOUCH_ADDR    0x15
#define PIN_TOUCH_RST 10
#define PIN_TOUCH_INT 9
#define DRV2605_ADDR  0x5A

// Rotary knob: two switch lines, each pulses low once per detent in its direction
#define PIN_ENC_A     8   // clockwise
#define PIN_ENC_B     7   // counter-clockwise

// Battery sense: ADC1 CH0, 1:2 divider
#define PIN_BAT_ADC   1
