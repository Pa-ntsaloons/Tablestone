#include "display.h"
#include <Arduino.h>
#include <lvgl.h>
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_heap_caps.h"
#include "esp_lcd_sh8601.h"
#include "board.h"

// Panel vendor init table (from the Waveshare demo for this exact panel).
static const sh8601_lcd_init_cmd_t kInit[] = {
  {0xF0,(uint8_t[]){0x28},1,0},{0xF2,(uint8_t[]){0x28},1,0},{0x73,(uint8_t[]){0xF0},1,0},{0x7C,(uint8_t[]){0xD1},1,0},
  {0x83,(uint8_t[]){0xE0},1,0},{0x84,(uint8_t[]){0x61},1,0},{0xF2,(uint8_t[]){0x82},1,0},{0xF0,(uint8_t[]){0x00},1,0},
  {0xF0,(uint8_t[]){0x01},1,0},{0xF1,(uint8_t[]){0x01},1,0},{0xB0,(uint8_t[]){0x56},1,0},{0xB1,(uint8_t[]){0x4D},1,0},
  {0xB2,(uint8_t[]){0x24},1,0},{0xB4,(uint8_t[]){0x87},1,0},{0xB5,(uint8_t[]){0x44},1,0},{0xB6,(uint8_t[]){0x8B},1,0},
  {0xB7,(uint8_t[]){0x40},1,0},{0xB8,(uint8_t[]){0x86},1,0},{0xBA,(uint8_t[]){0x00},1,0},{0xBB,(uint8_t[]){0x08},1,0},
  {0xBC,(uint8_t[]){0x08},1,0},{0xBD,(uint8_t[]){0x00},1,0},{0xC0,(uint8_t[]){0x80},1,0},{0xC1,(uint8_t[]){0x10},1,0},
  {0xC2,(uint8_t[]){0x37},1,0},{0xC3,(uint8_t[]){0x80},1,0},{0xC4,(uint8_t[]){0x10},1,0},{0xC5,(uint8_t[]){0x37},1,0},
  {0xC6,(uint8_t[]){0xA9},1,0},{0xC7,(uint8_t[]){0x41},1,0},{0xC8,(uint8_t[]){0x01},1,0},{0xC9,(uint8_t[]){0xA9},1,0},
  {0xCA,(uint8_t[]){0x41},1,0},{0xCB,(uint8_t[]){0x01},1,0},{0xD0,(uint8_t[]){0x91},1,0},{0xD1,(uint8_t[]){0x68},1,0},
  {0xD2,(uint8_t[]){0x68},1,0},{0xF5,(uint8_t[]){0x00,0xA5},2,0},{0xDD,(uint8_t[]){0x4F},1,0},{0xDE,(uint8_t[]){0x4F},1,0},
  {0xF1,(uint8_t[]){0x10},1,0},{0xF0,(uint8_t[]){0x00},1,0},{0xF0,(uint8_t[]){0x02},1,0},
  {0xE0,(uint8_t[]){0xF0,0x0A,0x10,0x09,0x09,0x36,0x35,0x33,0x4A,0x29,0x15,0x15,0x2E,0x34},14,0},
  {0xE1,(uint8_t[]){0xF0,0x0A,0x0F,0x08,0x08,0x05,0x34,0x33,0x4A,0x39,0x15,0x15,0x2D,0x33},14,0},
  {0xF0,(uint8_t[]){0x10},1,0},{0xF3,(uint8_t[]){0x10},1,0},{0xE0,(uint8_t[]){0x07},1,0},{0xE1,(uint8_t[]){0x00},1,0},
  {0xE2,(uint8_t[]){0x00},1,0},{0xE3,(uint8_t[]){0x00},1,0},{0xE4,(uint8_t[]){0xE0},1,0},{0xE5,(uint8_t[]){0x06},1,0},
  {0xE6,(uint8_t[]){0x21},1,0},{0xE7,(uint8_t[]){0x01},1,0},{0xE8,(uint8_t[]){0x05},1,0},{0xE9,(uint8_t[]){0x02},1,0},
  {0xEA,(uint8_t[]){0xDA},1,0},{0xEB,(uint8_t[]){0x00},1,0},{0xEC,(uint8_t[]){0x00},1,0},{0xED,(uint8_t[]){0x0F},1,0},
  {0xEE,(uint8_t[]){0x00},1,0},{0xEF,(uint8_t[]){0x00},1,0},{0xF8,(uint8_t[]){0x00},1,0},{0xF9,(uint8_t[]){0x00},1,0},
  {0xFA,(uint8_t[]){0x00},1,0},{0xFB,(uint8_t[]){0x00},1,0},{0xFC,(uint8_t[]){0x00},1,0},{0xFD,(uint8_t[]){0x00},1,0},
  {0xFE,(uint8_t[]){0x00},1,0},{0xFF,(uint8_t[]){0x00},1,0},{0x60,(uint8_t[]){0x40},1,0},{0x61,(uint8_t[]){0x04},1,0},
  {0x62,(uint8_t[]){0x00},1,0},{0x63,(uint8_t[]){0x42},1,0},{0x64,(uint8_t[]){0xD9},1,0},{0x65,(uint8_t[]){0x00},1,0},
  {0x66,(uint8_t[]){0x00},1,0},{0x67,(uint8_t[]){0x00},1,0},{0x68,(uint8_t[]){0x00},1,0},{0x69,(uint8_t[]){0x00},1,0},
  {0x6A,(uint8_t[]){0x00},1,0},{0x6B,(uint8_t[]){0x00},1,0},{0x70,(uint8_t[]){0x40},1,0},{0x71,(uint8_t[]){0x03},1,0},
  {0x72,(uint8_t[]){0x00},1,0},{0x73,(uint8_t[]){0x42},1,0},{0x74,(uint8_t[]){0xD8},1,0},{0x75,(uint8_t[]){0x00},1,0},
  {0x76,(uint8_t[]){0x00},1,0},{0x77,(uint8_t[]){0x00},1,0},{0x78,(uint8_t[]){0x00},1,0},{0x79,(uint8_t[]){0x00},1,0},
  {0x7A,(uint8_t[]){0x00},1,0},{0x7B,(uint8_t[]){0x00},1,0},{0x80,(uint8_t[]){0x48},1,0},{0x81,(uint8_t[]){0x00},1,0},
  {0x82,(uint8_t[]){0x06},1,0},{0x83,(uint8_t[]){0x02},1,0},{0x84,(uint8_t[]){0xD6},1,0},{0x85,(uint8_t[]){0x04},1,0},
  {0x86,(uint8_t[]){0x00},1,0},{0x87,(uint8_t[]){0x00},1,0},{0x88,(uint8_t[]){0x48},1,0},{0x89,(uint8_t[]){0x00},1,0},
  {0x8A,(uint8_t[]){0x08},1,0},{0x8B,(uint8_t[]){0x02},1,0},{0x8C,(uint8_t[]){0xD8},1,0},{0x8D,(uint8_t[]){0x04},1,0},
  {0x8E,(uint8_t[]){0x00},1,0},{0x8F,(uint8_t[]){0x00},1,0},{0x90,(uint8_t[]){0x48},1,0},{0x91,(uint8_t[]){0x00},1,0},
  {0x92,(uint8_t[]){0x0A},1,0},{0x93,(uint8_t[]){0x02},1,0},{0x94,(uint8_t[]){0xDA},1,0},{0x95,(uint8_t[]){0x04},1,0},
  {0x96,(uint8_t[]){0x00},1,0},{0x97,(uint8_t[]){0x00},1,0},{0x98,(uint8_t[]){0x48},1,0},{0x99,(uint8_t[]){0x00},1,0},
  {0x9A,(uint8_t[]){0x0C},1,0},{0x9B,(uint8_t[]){0x02},1,0},{0x9C,(uint8_t[]){0xDC},1,0},{0x9D,(uint8_t[]){0x04},1,0},
  {0x9E,(uint8_t[]){0x00},1,0},{0x9F,(uint8_t[]){0x00},1,0},{0xA0,(uint8_t[]){0x48},1,0},{0xA1,(uint8_t[]){0x00},1,0},
  {0xA2,(uint8_t[]){0x05},1,0},{0xA3,(uint8_t[]){0x02},1,0},{0xA4,(uint8_t[]){0xD5},1,0},{0xA5,(uint8_t[]){0x04},1,0},
  {0xA6,(uint8_t[]){0x00},1,0},{0xA7,(uint8_t[]){0x00},1,0},{0xA8,(uint8_t[]){0x48},1,0},{0xA9,(uint8_t[]){0x00},1,0},
  {0xAA,(uint8_t[]){0x07},1,0},{0xAB,(uint8_t[]){0x02},1,0},{0xAC,(uint8_t[]){0xD7},1,0},{0xAD,(uint8_t[]){0x04},1,0},
  {0xAE,(uint8_t[]){0x00},1,0},{0xAF,(uint8_t[]){0x00},1,0},{0xB0,(uint8_t[]){0x48},1,0},{0xB1,(uint8_t[]){0x00},1,0},
  {0xB2,(uint8_t[]){0x09},1,0},{0xB3,(uint8_t[]){0x02},1,0},{0xB4,(uint8_t[]){0xD9},1,0},{0xB5,(uint8_t[]){0x04},1,0},
  {0xB6,(uint8_t[]){0x00},1,0},{0xB7,(uint8_t[]){0x00},1,0},{0xB8,(uint8_t[]){0x48},1,0},{0xB9,(uint8_t[]){0x00},1,0},
  {0xBA,(uint8_t[]){0x0B},1,0},{0xBB,(uint8_t[]){0x02},1,0},{0xBC,(uint8_t[]){0xDB},1,0},{0xBD,(uint8_t[]){0x04},1,0},
  {0xBE,(uint8_t[]){0x00},1,0},{0xBF,(uint8_t[]){0x00},1,0},{0xC0,(uint8_t[]){0x10},1,0},{0xC1,(uint8_t[]){0x47},1,0},
  {0xC2,(uint8_t[]){0x56},1,0},{0xC3,(uint8_t[]){0x65},1,0},{0xC4,(uint8_t[]){0x74},1,0},{0xC5,(uint8_t[]){0x88},1,0},
  {0xC6,(uint8_t[]){0x99},1,0},{0xC7,(uint8_t[]){0x01},1,0},{0xC8,(uint8_t[]){0xBB},1,0},{0xC9,(uint8_t[]){0xAA},1,0},
  {0xD0,(uint8_t[]){0x10},1,0},{0xD1,(uint8_t[]){0x47},1,0},{0xD2,(uint8_t[]){0x56},1,0},{0xD3,(uint8_t[]){0x65},1,0},
  {0xD4,(uint8_t[]){0x74},1,0},{0xD5,(uint8_t[]){0x88},1,0},{0xD6,(uint8_t[]){0x99},1,0},{0xD7,(uint8_t[]){0x01},1,0},
  {0xD8,(uint8_t[]){0xBB},1,0},{0xD9,(uint8_t[]){0xAA},1,0},{0xF3,(uint8_t[]){0x01},1,0},{0xF0,(uint8_t[]){0x00},1,0},
  {0x21,(uint8_t[]){0x00},1,0},{0x11,(uint8_t[]){0x00},1,120},{0x29,(uint8_t[]){0x00},1,0},{0x36,(uint8_t[]){0x00},1,0},
};

static constexpr int BUF_LINES = 60;           // 360x60 px x2 buffers, internal DMA RAM
static lv_disp_draw_buf_t s_drawBuf;
static lv_disp_drv_t s_dispDrv;
static esp_lcd_panel_handle_t s_panel = nullptr;

static bool IRAM_ATTR onTransDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void* ctx) {
  lv_disp_flush_ready((lv_disp_drv_t*)ctx);
  return false;
}

static uint16_t* s_capture = nullptr;

static void flushCb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
  if (s_capture) {
    int w = a->x2 - a->x1 + 1;
    for (int y = a->y1; y <= a->y2; y++)
      memcpy(s_capture + y * LCD_W + a->x1, (uint16_t*)px + (y - a->y1) * w, w * 2);
  }
  esp_lcd_panel_draw_bitmap(s_panel, a->x1, a->y1, a->x2 + 1, a->y2 + 1, px);
}

// Panel needs even-aligned windows.
static void rounderCb(lv_disp_drv_t*, lv_area_t* a) {
  a->x1 &= ~1; a->y1 &= ~1;
  a->x2 |= 1;  a->y2 |= 1;
}

void display_set_backlight(uint8_t duty) { ledcWrite(PIN_LCD_BL, duty); }

bool display_init() {
  ledcAttach(PIN_LCD_BL, 50000, 8);
  display_set_backlight(0);  // stay dark until first frame is drawn

  spi_bus_config_t bus = {};
  bus.data0_io_num = PIN_LCD_D0;
  bus.data1_io_num = PIN_LCD_D1;
  bus.sclk_io_num = PIN_LCD_CLK;
  bus.data2_io_num = PIN_LCD_D2;
  bus.data3_io_num = PIN_LCD_D3;
  bus.max_transfer_sz = LCD_W * BUF_LINES * 2;
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;

  esp_lcd_panel_io_handle_t io = nullptr;
  esp_lcd_panel_io_spi_config_t ioCfg = {};
  ioCfg.cs_gpio_num = (gpio_num_t)PIN_LCD_CS;
  ioCfg.dc_gpio_num = GPIO_NUM_NC;
  ioCfg.spi_mode = 0;
  ioCfg.pclk_hz = LCD_PCLK_HZ;
  ioCfg.trans_queue_depth = 10;
  ioCfg.on_color_trans_done = onTransDone;
  ioCfg.user_ctx = &s_dispDrv;
  ioCfg.lcd_cmd_bits = 32;
  ioCfg.lcd_param_bits = 8;
  ioCfg.flags.quad_mode = true;
  if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &ioCfg, &io) != ESP_OK) return false;

  sh8601_vendor_config_t vendor = {};
  vendor.init_cmds = kInit;
  vendor.init_cmds_size = sizeof(kInit) / sizeof(kInit[0]);
  vendor.flags.use_qspi_interface = 1;

  esp_lcd_panel_dev_config_t pcfg = {};
  pcfg.reset_gpio_num = (gpio_num_t)PIN_LCD_RST;
  pcfg.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
  pcfg.bits_per_pixel = 16;
  pcfg.vendor_config = &vendor;
  if (esp_lcd_new_panel_sh8601(io, &pcfg, &s_panel) != ESP_OK) return false;
  esp_lcd_panel_reset(s_panel);
  if (esp_lcd_panel_init(s_panel) != ESP_OK) return false;

  lv_init();
  size_t bytes = LCD_W * BUF_LINES * sizeof(lv_color_t);
  auto* b1 = (lv_color_t*)heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  auto* b2 = (lv_color_t*)heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!b1 || !b2) return false;
  lv_disp_draw_buf_init(&s_drawBuf, b1, b2, LCD_W * BUF_LINES);

  lv_disp_drv_init(&s_dispDrv);
  s_dispDrv.hor_res = LCD_W;
  s_dispDrv.ver_res = LCD_H;
  s_dispDrv.flush_cb = flushCb;
  s_dispDrv.rounder_cb = rounderCb;
  s_dispDrv.draw_buf = &s_drawBuf;
  s_dispDrv.sw_rotate = 1;
  lv_disp_drv_register(&s_dispDrv);
  return true;
}

void display_set_rotation(uint8_t q) {
  q &= 3;
  lv_disp_t* d = lv_disp_get_default();
  if (lv_disp_get_rotation(d) != (lv_disp_rot_t)q) lv_disp_set_rotation(d, (lv_disp_rot_t)q);
}

// The same mapping LVGL applies to its own input devices (lv_indev.c).
void display_touch_map(int16_t& x, int16_t& y) {
  lv_disp_rot_t r = lv_disp_get_rotation(lv_disp_get_default());
  if (r == LV_DISP_ROT_180 || r == LV_DISP_ROT_270) { x = LCD_W - x - 1; y = LCD_H - y - 1; }
  if (r == LV_DISP_ROT_90 || r == LV_DISP_ROT_270) { int16_t t = y; y = x; x = LCD_H - t - 1; }
}

void display_capture(uint16_t* fb) {
  s_capture = fb;
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
  s_capture = nullptr;
}
