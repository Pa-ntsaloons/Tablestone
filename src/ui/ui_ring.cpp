// Counter ring: double-tap a player -> buttons around the edge (life, poison, commander damage, counters,
// monarch, name). Tap one, turn the knob. In the all-players view the whole ring turns to face that player.
#include "ui_internal.h"

LV_IMG_DECLARE(ico_crown);
LV_IMG_DECLARE(ico_infect);   // the poison symbol
LV_IMG_DECLARE(ico_energy);
LV_IMG_DECLARE(ico_exp);
LV_IMG_DECLARE(ico_rad);

constexpr uint8_t RG_DONE = 0xFE;
constexpr uint8_t RG_NAME = 0xFD;
constexpr int RG_MAX = 20;
constexpr int RG_LW = 50, RG_LH = 16, RG_CW = 200, RG_CH = 140;   // word canvas, centre canvas
constexpr int RG_ICO = 40;                                        // symbol canvas

static struct {
  lv_obj_t* ov = nullptr;
  uint8_t item[RG_MAX];
  lv_obj_t* btn[RG_MAX];
  lv_obj_t* btnLbl[RG_MAX];
  int n = 0;
  int rot;                       // degrees: the ring turns to face the player it belongs to
  lv_obj_t* ctr;                 // centre text canvas
  char ctrKey[64];
  lv_color_t lblBg[RG_MAX];
  char lblKey[RG_MAX][16];
  int btnR = 27, lw = 50;        // inner radius of a button; width of its word canvas
} rg;

bool ringOpen() { return rg.ov != nullptr; }
void ringForget() { rg.ov = nullptr; }

static bool isCmd(uint8_t it) { return it >= F_CMD0 && it < F_CMD0 + MAXP * 2; }

// Counters with a well-known symbol show it instead of a word (the ring title still names it).
static const lv_img_dsc_t* ringIcon(uint8_t it) {
  if (it == F_MONARCH) return &ico_crown;
  if (it == F_POISON) return &ico_infect;
  if (it >= F_CTR0 && it < F_CTR0 + NCTR) {
    const char* n = G->preset().ctr[it - F_CTR0];
    if (!n) return nullptr;
    if (!strcmp(n, "Energy")) return &ico_energy;
    if (!strcmp(n, "Exp")) return &ico_exp;
    if (!strcmp(n, "Rad")) return &ico_rad;
  }
  return nullptr;
}

static float ringAngle(int k) { return -90.0f + k * 360.0f / rg.n + rg.rot; }

// Fill a canvas that sits inside a round button: button colour inside the button's inner circle,
// overlay black outside it, so a turned square never shows corners past the circle.
static void canvasRoundBg(lv_obj_t* c, int w, int h, lv_color_t bg) {
  lv_canvas_fill_bg(c, lv_color_black(), LV_OPA_COVER);
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = bg; d.bg_opa = LV_OPA_COVER; d.radius = LV_RADIUS_CIRCLE;
  lv_canvas_draw_rect(c, w / 2 - rg.btnR, h / 2 - rg.btnR, rg.btnR * 2, rg.btnR * 2, &d);
}

// A canvas centred in its parent and turned with the ring. Quarter turns need no smoothing (and smoothing
// leaves dark edges).
static lv_obj_t* turnedCanvas(lv_obj_t* par, lv_color_t* buf, int w, int h) {
  lv_obj_t* c = lv_canvas_create(par);
  lv_canvas_set_buffer(c, buf, w, h, LV_IMG_CF_TRUE_COLOR);
  lv_obj_center(c);
  lv_img_set_pivot(c, w / 2, h / 2);
  lv_img_set_antialias(c, rg.rot % 90 != 0);
  lv_img_set_angle(c, rg.rot * 10);
  return c;
}

// Button words and the centre are drawn on small canvases so they can be turned toward the player.
static void ringLblDraw(int k, const char* t) {
  if (!strcmp(rg.lblKey[k], t)) return;
  cpyStr(rg.lblKey[k], t, sizeof rg.lblKey[k]);
  canvasRoundBg(rg.btnLbl[k], rg.lw, RG_LH, rg.lblBg[k]);
  if (!t[0]) return;
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.font = &lv_font_montserrat_14; d.color = C_TXT; d.align = LV_TEXT_ALIGN_CENTER;
  lv_canvas_draw_text(rg.btnLbl[k], 0, 0, rg.lw, &d, t);
}

static void ringCtrDraw(const char* title, lv_color_t tc, const char* val, int v, const char* sub, lv_color_t sc) {
  char key[64];
  snprintf(key, sizeof key, "%s|%04x|%s|%s|%04x", title, tc.full, val, sub, sc.full);
  if (!strcmp(key, rg.ctrKey)) return;
  strcpy(rg.ctrKey, key);
  lv_obj_t* c = rg.ctr;
  lv_canvas_fill_bg(c, lv_color_black(), LV_OPA_COVER);
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.align = LV_TEXT_ALIGN_CENTER;
  d.font = &lv_font_montserrat_20; d.color = tc;
  lv_canvas_draw_text(c, 0, 4, RG_CW, &d, title);
  const lv_font_t* f = numFont(v, false);
  lv_point_t sz;
  lv_txt_get_size(&sz, val, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  if (sz.x > RG_CW - 8) f = &font_num58;
  int fh = lv_font_get_line_height(f);
  d.font = f; d.color = C_TXT;
  lv_canvas_draw_text(c, 0, 72 - fh / 2, RG_CW, &d, val);
  d.font = &lv_font_montserrat_14; d.color = sc;
  lv_canvas_draw_text(c, 0, RG_CH - 20, RG_CW, &d, sub);
}

static void ringLabel(uint8_t it, char* out, int n) {
  const PresetDef& P = G->preset();
  if (it == F_LIFE) snprintf(out, n, "%s", P.mainLabel);
  else if (it == F_POISON) snprintf(out, n, "PSN");
  else if (isCmd(it)) snprintf(out, n, (gv.field == it + 1) ? "CMD B" : "CMD");
  else if (it >= F_CTR0 && it < F_CTR0 + NCTR) snprintf(out, n, "%s", P.ctr[it - F_CTR0]);
  else if (it == F_MONARCH) snprintf(out, n, "%s", "");   // crown icon
  else if (it == RG_NAME) snprintf(out, n, "NAME");
  else snprintf(out, n, "OK");
}

void refreshRing(uint32_t now) {
  int sel = G->s.sel;
  char b[40];
  for (int k = 0; k < rg.n; k++) {
    uint8_t it = rg.item[k];
    bool active = it == gv.field || (isCmd(it) && gv.field == it + 1) || (it == F_MONARCH && G->s.monarch == sel);
    lv_color_t bc = active ? C_TXT : lv_color_hex(0x000000);
    if (lv_obj_get_style_border_color(rg.btn[k], 0).full != bc.full) lv_obj_set_style_border_color(rg.btn[k], bc, 0);
    ringLabel(it, b, sizeof b);
    if (ringIcon(it)) b[0] = 0;   // the symbol replaces the word
    ringLblDraw(k, b);
  }
  char f[24], vb[16], sb[40];
  G->fieldName(gv.field, f, sizeof f);
  int v = G->get(sel, gv.field);
  snprintf(vb, sizeof vb, "%d", v);
  int pd = pendingDelta(sel, gv.field, now);
  lv_color_t sc = C_MUTED;
  if (pd) { fmtDelta(sb, sizeof sb, pd); sc = pd > 0 ? C_UP : C_DOWN; }
  else snprintf(sb, sizeof sb, "P%d  %s %d", sel + 1, G->preset().mainLabel, G->s.p[sel].life);
  ringCtrDraw(f, pcol(sel), vb, v, sb, sc);
}

void closeRing() {
  if (!rg.ov) return;
  lv_obj_del(rg.ov);
  rg.ov = nullptr;
  gv.field = F_LIFE;
  G->seal();
}

static lv_color_t ringBtnColor(uint8_t it) {
  if (isCmd(it)) return pcol((it - F_CMD0) / 2);
  if (it == RG_DONE) return lv_color_hex(0x1F5130);
  if (it == F_MONARCH) return lv_color_hex(0x6B5310);
  if (it == RG_NAME) return lv_color_hex(0x23395E);
  return lv_color_hex(0x2A2A2A);
}

// Symbols are painted onto a canvas: LVGL can't turn an alpha-only image.
static void ringSymbol(lv_obj_t* b, int k, uint8_t it, const lv_img_dsc_t* ic, lv_color_t bg) {
  static lv_color_t* icoBuf = nullptr;
  if (!icoBuf) icoBuf = psramCanvas(RG_ICO, RG_ICO, RG_MAX);
  lv_obj_t* im = turnedCanvas(b, icoBuf + k * RG_ICO * RG_ICO, RG_ICO, RG_ICO);
  canvasRoundBg(im, RG_ICO, RG_ICO, bg);
  uint32_t tint = it == F_MONARCH ? 0xFFC940 : it == F_POISON ? 0x7CD13A : 0xFFFFFF;
  if (ic == &ico_rad) tint = 0xF2D600;
  lv_draw_img_dsc_t dd;
  lv_draw_img_dsc_init(&dd);
  dd.recolor = lv_color_hex(tint);
  dd.recolor_opa = LV_OPA_COVER;
  lv_canvas_draw_img(im, 0, 0, ic, &dd);
}

void openRing(uint32_t now) {
  const PresetDef& P = G->preset();
  int sel = G->s.sel;
  rg.n = 0;
  rg.item[rg.n++] = F_LIFE;
  if (P.flags & PF_POISON) rg.item[rg.n++] = F_POISON;
  if (P.flags & PF_CMD)
    for (int j = 0; j < G->s.nPlayers; j++) if (j != sel) rg.item[rg.n++] = F_CMD0 + j * 2;
  for (int k = 0; k < NCTR; k++) if (P.ctr[k]) rg.item[rg.n++] = F_CTR0 + k;
  if (P.flags & PF_MONARCH) rg.item[rg.n++] = F_MONARCH;
  rg.item[rg.n++] = RG_NAME;
  rg.item[rg.n++] = RG_DONE;

  rg.ov = overlay(6, pcol(sel));
  // All-players view: face the player's seat. Single-player view is upright, so the ring is too.
  rg.rot = (S->faceText && G->s.nPlayers > 1 && gv.view == View::Arena) ? seatFacing(sel) : 0;
  static lv_color_t* ctrBuf = nullptr;
  static lv_color_t* lblBuf = nullptr;
  if (!ctrBuf) ctrBuf = psramCanvas(RG_CW, RG_CH);
  if (!lblBuf) lblBuf = psramCanvas(RG_LW, RG_LH, RG_MAX);
  rg.ctr = turnedCanvas(rg.ov, ctrBuf, RG_CW, RG_CH);   // first, so the buttons draw over its corners
  rg.ctrKey[0] = 0;
  int bs = rg.n > 11 ? 52 : 60;
  rg.btnR = bs / 2 - 3;   // inside the 3 px border
  rg.lw = rg.btnR * 2 - 2 < RG_LW ? rg.btnR * 2 - 2 : RG_LW;
  for (int k = 0; k < rg.n; k++) {
    uint8_t it = rg.item[k];
    float a = ringAngle(k) * DEG_TO_RAD;
    lv_color_t bg = ringBtnColor(it);
    lv_obj_t* b = roundBtn(rg.ov, (int)lroundf(142 * cosf(a)), (int)lroundf(142 * sinf(a)), bs, bg);
    lv_obj_set_style_border_width(b, 3, 0);
    lv_obj_set_style_border_color(b, lv_color_black(), 0);
    rg.btn[k] = b;
    const lv_img_dsc_t* ic = ringIcon(it);
    if (ic) ringSymbol(b, k, it, ic, bg);
    lv_obj_t* lc = turnedCanvas(b, lblBuf + k * (LV_CANVAS_BUF_SIZE_TRUE_COLOR(RG_LW, RG_LH) / sizeof(lv_color_t)),
                                rg.lw, RG_LH);
    rg.lblBg[k] = bg;
    rg.lblKey[k][0] = 1; rg.lblKey[k][1] = 0;   // force the first draw
    if (ic) lv_obj_add_flag(lc, LV_OBJ_FLAG_HIDDEN);
    rg.btnLbl[k] = lc;
  }
  gv.field = F_LIFE;
  gv.fieldTouchedMs = now;
  refreshRing(now);
}

static void ringTap(int16_t x, int16_t y, uint32_t now) {
  if (touchDist(x, y) < 95) { haptic(Buzz::Press); closeRing(); return; }
  uint8_t it = rg.item[nearestAngle(touchAngle(x, y), rg.n, ringAngle)];
  haptic(Buzz::Press);
  gv.fieldTouchedMs = now;
  G->seal();
  if (it == RG_DONE) { closeRing(); return; }
  if (it == RG_NAME) { closeRing(); showNames(G->s.sel); return; }
  if (it == F_MONARCH) { G->setMonarch(G->s.sel, now); link_local_abs(F_MONARCH, G->s.monarch, now); refreshRing(now); return; }
  if (isCmd(it) && gv.field == it) gv.field = it + 1;   // second tap: partner
  else gv.field = it;
  refreshRing(now);
}

void ringGesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Tap) ringTap(e.x, e.y, now);
  else if (e.g == Gest::Long || e.g == Gest::SwipeD || e.g == Gest::SwipeU) { haptic(Buzz::Press); closeRing(); }
}
