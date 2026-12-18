// Small building blocks shared by every screen: labels, round buttons, overlays, the wheel list.
#include "ui_internal.h"
#include "hw/display.h"
#include "esp_heap_caps.h"
#include "hw/power.h"

const uint32_t PCOL[MAXP] = {0xE5484D, 0x3E8BFF, 0x30C37A, 0xF5A524, 0xA970FF, 0x12B5C9};

lv_obj_t* box(lv_obj_t* par) {
  lv_obj_t* o = lv_obj_create(par);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_pad_all(o, 0, 0);
  lv_obj_set_style_border_width(o, 0, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
  return o;
}

lv_obj_t* label(lv_obj_t* par, const lv_font_t* f, lv_color_t c, int x, int y, const char* t) {
  lv_obj_t* l = lv_label_create(par);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(l, t);
  lv_obj_align(l, LV_ALIGN_CENTER, x, y);
  return l;
}

void setText(lv_obj_t* l, const char* t) {
  if (strcmp(lv_label_get_text(l), t) != 0) lv_label_set_text(l, t);
}
void setColor(lv_obj_t* l, lv_color_t c) {
  if (lv_obj_get_style_text_color(l, 0).full != c.full) lv_obj_set_style_text_color(l, c, 0);
}
void setFont(lv_obj_t* l, const lv_font_t* f) {
  if (lv_obj_get_style_text_font(l, 0) != f) lv_obj_set_style_text_font(l, f, 0);
}

lv_obj_t* arc(lv_obj_t* par, int size, int width, lv_color_t c, int a0, int a1) {
  lv_obj_t* a = lv_arc_create(par);
  lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(a, size, size);
  lv_obj_center(a);
  lv_arc_set_bg_angles(a, a0, a1);
  lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
  lv_obj_set_style_arc_color(a, c, LV_PART_MAIN);
  lv_obj_set_style_arc_opa(a, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
  lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
  lv_obj_set_style_pad_all(a, 0, LV_PART_KNOB);
  return a;
}

lv_obj_t* roundBtn(lv_obj_t* par, int x, int y, int size, lv_color_t bg, const char* sym) {
  lv_obj_t* b = box(par);
  lv_obj_set_size(b, size, size);
  lv_obj_align(b, LV_ALIGN_CENTER, x, y);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(b, bg, 0);
  if (sym) label(b, &lv_font_montserrat_20, C_TXT, 0, 0, sym);
  return b;
}

lv_obj_t* overlay(int border, lv_color_t borderColor) {
  lv_obj_t* o = box(root);
  lv_obj_set_size(o, LCD_W, LCD_H);
  lv_obj_center(o);
  lv_obj_set_style_bg_color(o, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(o, border, 0);
  lv_obj_set_style_border_color(o, borderColor, 0);
  return o;
}

lv_color_t* psramCanvas(int w, int h, int count) {
  return (lv_color_t*)heap_caps_malloc(count * LV_CANVAS_BUF_SIZE_TRUE_COLOR(w, h), MALLOC_CAP_SPIRAM);
}

// The visible way back: a small arrow at the left edge. A tap there counts as the back swipe.
constexpr int BACK_X = 20, BACK_SIZE = 32, BACK_HIT = 28;
static lv_obj_t* s_back = nullptr;

void backBtn() {
  s_back = roundBtn(root, BACK_X - LCD_W / 2, 0, BACK_SIZE, lv_color_hex(0x2A2A2A), LV_SYMBOL_LEFT);
}

bool backHit(int16_t x, int16_t y) {
  if (!s_back) return false;
  int dx = x - BACK_X, dy = y - LCD_H / 2;
  return dx * dx + dy * dy < BACK_HIT * BACK_HIT;
}

void newRoot() {
  display_set_rotation(0);   // screens are upright unless they ask to face a player (faceSeat)
  s_back = nullptr;
  if (root) lv_obj_del(root);
  root = box(lv_scr_act());
  lv_obj_set_size(root, LCD_W, LCD_H);
  lv_obj_center(root);
}

// Turn the whole screen to the quarter nearest a player's seat (arena view, face-text on), as the ring does.
void faceSeat(int player, int n) {
  if (!n) n = G->s.nPlayers;
  if (!S->faceText || n < 2 || gv.view != View::Arena || player < 0) return;
  int a = (((int)lroundf(seatAngle(player, n) - 90.0f)) % 360 + 360) % 360;
  int q = ((a + 45) / 90) % 4;                    // quarter turns clockwise
  display_set_rotation((4 - q) % 4);              // LVGL's quarters turn the other way
}

const lv_font_t* numFont(int v, bool big) {
  int len = (v < 0) + (abs(v) >= 1000 ? 4 : abs(v) >= 100 ? 3 : abs(v) >= 10 ? 2 : 1) + (abs(v) >= 10000);
  if (big) return len <= 3 ? &font_num120 : &font_num76;
  return len <= 3 ? &font_num76 : &font_num40;
}

void battText(char* out, int n) {
  if (power_external()) { snprintf(out, n, LV_SYMBOL_CHARGE); return; }
  int p = power_pct();
  const char* sym = p > 80 ? LV_SYMBOL_BATTERY_FULL : p > 55 ? LV_SYMBOL_BATTERY_3 : p > 30 ? LV_SYMBOL_BATTERY_2
                  : p > 10 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
  snprintf(out, n, "%s %d%%", sym, p);
}

void cpyStr(char* d, const char* s, int n) { strncpy(d, s, n - 1); d[n - 1] = 0; }

static int textW(const char* s, const lv_font_t* f) {
  lv_point_t sz;
  lv_txt_get_size(&sz, s, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  return sz.x;
}

void fitText(char* s, const lv_font_t* f, int maxW) {
  if (textW(s, f) <= maxW) return;
  for (int len = strlen(s); len > 1;) {
    len--;                                          // one letter fewer, and no space before the ".."
    while (len > 1 && s[len - 1] == ' ') len--;
    s[len] = 0;
    strcat(s, "..");
    if (textW(s, f) <= maxW) return;
    s[len] = 0;
  }
}

// ---------------------------------------------------------------- touch geometry
float touchDist(int16_t x, int16_t y) {
  float dx = x - LCD_W / 2, dy = y - LCD_H / 2;
  return sqrtf(dx * dx + dy * dy);
}

float touchAngle(int16_t x, int16_t y) { return atan2f((float)(y - LCD_H / 2), (float)(x - LCD_W / 2)) * RAD_TO_DEG; }

int nearestAngle(float a, int n, float (*angleOf)(int k)) {
  int best = 0; float bd = 999;
  for (int k = 0; k < n; k++) {
    float d = fmodf(a - angleOf(k), 360.0f);   // any angles, even past 360 or negative
    if (d < 0) d += 360.0f;
    if (d > 180.0f) d = 360.0f - d;
    if (d < bd) { bd = d; best = k; }
  }
  return best;
}

// ---------------------------------------------------------------- wheel list
void wheelBuild(Wheel& w, lv_obj_t* par, int count, ItemFn fn, int idx) {
  w.count = count; w.item = fn; w.idx = idx;
  w.pill = box(par);
  lv_obj_set_size(w.pill, 290, 54);
  lv_obj_center(w.pill);
  lv_obj_set_style_radius(w.pill, 27, 0);
  lv_obj_set_style_bg_color(w.pill, lv_color_hex(0x1C1C1C), 0);
  lv_obj_set_style_bg_opa(w.pill, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(w.pill, 2, 0);
  lv_obj_set_style_border_color(w.pill, lv_color_hex(0x3A3A3A), 0);
  static const int ys[WSLOTS] = {-112, -60, 0, 60, 112};
  static const lv_font_t* fs[WSLOTS] = {&lv_font_montserrat_14, &lv_font_montserrat_20, &lv_font_montserrat_28,
                                        &lv_font_montserrat_20, &lv_font_montserrat_14};
  for (int k = 0; k < WSLOTS; k++) {
    w.lbl[k] = label(par, fs[k], k == 2 ? C_TXT : (k == 1 || k == 3) ? C_MUTED : C_FAINT, 0, ys[k]);
    lv_label_set_long_mode(w.lbl[k], LV_LABEL_LONG_CLIP);
    lv_obj_set_width(w.lbl[k], k == 2 ? 270 : 240);
    w.ico[k] = nullptr;
  }
  w.icon = nullptr;
}

// Give a wheel's middle rows a picture on the left; the text moves over to make room.
void wheelSetIcons(Wheel& w, lv_obj_t* par, IconFn fn) {
  w.icon = fn;
  for (int k = 1; k <= 3; k++) {
    w.ico[k] = lv_img_create(par);
    lv_obj_align(w.ico[k], LV_ALIGN_CENTER, k == 2 ? -112 : -100, k == 2 ? 0 : (k == 1 ? -60 : 60));
    lv_obj_set_style_img_recolor_opa(w.ico[k], LV_OPA_COVER, 0);
    lv_obj_align(w.lbl[k], LV_ALIGN_CENTER, 22, k == 2 ? 0 : (k == 1 ? -60 : 60));
    lv_obj_set_width(w.lbl[k], k == 2 ? 226 : 200);
  }
}

void wheelDraw(Wheel& w) {
  char buf[48];
  for (int k = 0; k < WSLOTS; k++) {
    int i = w.idx + k - 2;
    if (i >= 0 && i < w.count) w.item(i, buf, sizeof buf);
    else buf[0] = 0;
    // Too wide for its row (long names, "Supreme Rulers (4)"): one size smaller rather than cut off.
    static const lv_font_t* fs[WSLOTS] = {&lv_font_montserrat_14, &lv_font_montserrat_20, &lv_font_montserrat_28,
                                          &lv_font_montserrat_20, &lv_font_montserrat_14};
    const lv_font_t* f = fs[k];
    if (f != &lv_font_montserrat_14 && textW(buf, f) > lv_obj_get_style_width(w.lbl[k], LV_PART_MAIN) - 4)
      f = f == &lv_font_montserrat_28 ? &lv_font_montserrat_20 : &lv_font_montserrat_14;
    setFont(w.lbl[k], f);
    setText(w.lbl[k], buf);
    if (w.ico[k]) {
      uint32_t tint = 0xFFFFFF;
      const lv_img_dsc_t* src = (i >= 0 && i < w.count) ? w.icon(i, &tint) : nullptr;
      if (src) {
        lv_img_set_src(w.ico[k], src);
        if (k != 2) tint = (tint >> 1) & 0x7F7F7F;   // dimmer on the rows either side
        lv_obj_set_style_img_recolor(w.ico[k], lv_color_hex(tint), 0);
        lv_obj_clear_flag(w.ico[k], LV_OBJ_FLAG_HIDDEN);
      } else lv_obj_add_flag(w.ico[k], LV_OBJ_FLAG_HIDDEN);
    }
  }
}

void wheelSetEditing(Wheel& w, bool on) {
  lv_obj_set_style_border_color(w.pill, on ? C_ACCENT : lv_color_hex(0x3A3A3A), 0);
}

bool wheelMove(Wheel& w, int d) {
  int n = w.idx + d;
  if (n < 0) n = 0;
  if (n >= w.count) n = w.count - 1;
  if (n == w.idx) { haptic(Buzz::Edge); return false; }
  w.idx = n;
  haptic(Buzz::Tick);
  wheelDraw(w);
  return true;
}

// Which visible row (-2..2 relative to the highlighted one) a screen y falls on.
static int wheelRowAt(int16_t y) {
  int dy = y - LCD_H / 2;
  if (dy < -86) return -2;
  if (dy < -30) return -1;
  if (dy <= 30) return 0;
  if (dy <= 86) return 1;
  return 2;
}

bool wheelTapRow(Wheel& w, int16_t y) {
  int row = wheelRowAt(y);
  if (row == 0) return false;
  int target = w.idx + row;
  if (target >= 0 && target < w.count) wheelMove(w, row);
  return true;
}
