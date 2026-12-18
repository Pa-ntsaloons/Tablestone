// Dice roller: pick any mix of d4 / d6 / d8 / d10 / d12 / d20 / d100 around the edge, roll them all at once.
// Tap a die to pick it (and add one), turn the knob for how many; tap the centre to roll, Reset clears.
#include "ui_internal.h"

constexpr int ND = 7, DMAX = 10;                  // die types, most of one type
static const uint8_t SIDES[ND] = {4, 6, 8, 10, 12, 20, 100};
static const uint32_t DCOL[ND] = {0xE0533D, 0xF5A524, 0xE8D23A, 0x4ADE80, 0x3E8BFF, 0xA970FF, 0xE85AAE};
constexpr int CHIP_R = 138, CHIP = 64, HUB = 184;
constexpr int I_RESET = ND, I_BACK = ND + 1, NBTN = ND + 2;   // ring buttons: the dice, then reset and back
// The roll: the dice tumble around the centre (bouncing off its edge and each other), land, then the total.
constexpr int MAXT = 12;                          // dice drawn tumbling (the total still counts every die)
constexpr uint32_t TUMBLE_MS = 1100, LAND_MS = 900, FLICK_MS = 70, SETTLE_MS = 180;
LV_IMG_DECLARE(die_d4);
LV_IMG_DECLARE(die_d6);
LV_IMG_DECLARE(die_d8);
LV_IMG_DECLARE(die_d10);
LV_IMG_DECLARE(die_d12);
LV_IMG_DECLARE(die_d20);

// Nine around the edge, 40 degrees apart: back on the left (where every screen has it), then d4..d100
// clockwise over the top, reset at the lower left.
static float chipAngle(int k) { return k == I_BACK ? 180.0f : 180.0f + 40.0f * (k + 1); }

static struct {
  uint8_t count[ND] = {};
  uint8_t sel = 5;                                 // d20 to start with
  uint8_t res[ND][DMAX];
  int total = -1;                                  // -1: not rolled since the dice changed
  bool fromMenu = false;
  uint8_t phase = 0;                               // 0 idle, 1 tumbling, 2 landed
  uint32_t t0 = 0, lastStep = 0, lastFlick = 0, lastBump = 0;
  lv_obj_t* chip[NBTN];
  lv_obj_t* name[ND];
  lv_obj_t* cnt[ND];
  lv_obj_t *hub, *big, *line, *hint;
} dc;

struct Tumble { lv_obj_t *img, *num; float x, y, vx, vy, a, va, a0; uint8_t k, v; };
static Tumble tb[MAXT];
static int nt = 0;
static float tSize = 40, tLim = 60;               // drawn size of a die, how far its centre may stray

static int diceCount() { int n = 0; for (int k = 0; k < ND; k++) n += dc.count[k]; return n; }
static int rollOne(int k) { return 1 + esp_random() % SIDES[k]; }

// "2d6 + d20", or each die's numbers after a roll: "d6 3 5  d20 17".
static void describe(char* out, int n, bool results) {
  int l = 0;
  out[0] = 0;
  for (int k = 0; k < ND && l < n - 1; k++) {
    if (!dc.count[k]) continue;
    if (!results) {
      if (l) l += snprintf(out + l, n - l, " + ");
      if (dc.count[k] > 1) l += snprintf(out + l, n - l, "%d", dc.count[k]);   // "d20", not "1d20"
      l += snprintf(out + l, n - l, "d%d", SIDES[k]);
      continue;
    }
    l += snprintf(out + l, n - l, l ? "   d%d:" : "d%d:", SIDES[k]);
    for (int j = 0; j < dc.count[k] && l < n - 1; j++) l += snprintf(out + l, n - l, " %d", dc.res[k][j]);
  }
}

static void diceRefresh() {
  for (int k = 0; k < ND; k++) {
    bool on = dc.count[k] > 0, s = k == dc.sel;
    lv_color_t c = lv_color_hex(DCOL[k]);
    lv_obj_set_style_bg_color(dc.chip[k], on ? lv_color_mix(c, lv_color_black(), 150) : lv_color_hex(0x1A1A1A), 0);
    lv_obj_set_style_border_width(dc.chip[k], s ? 3 : on ? 2 : 0, 0);
    lv_obj_set_style_border_color(dc.chip[k], s ? C_TXT : c, 0);
    setColor(dc.name[k], on || s ? C_TXT : C_MUTED);
    char b[8];
    if (on) snprintf(b, sizeof b, "x%d", dc.count[k]); else b[0] = 0;
    setText(dc.cnt[k], b);
  }
  char t[200];
  bool rolled = dc.total >= 0;
  int n = diceCount();
  if (rolled) {
    lv_obj_set_style_text_font(dc.big, numFont(dc.total, false), 0);
    snprintf(t, sizeof t, "%d", dc.total);
    setText(dc.big, t);
    describe(t, sizeof t, true);
  } else {
    lv_obj_set_style_text_font(dc.big, &lv_font_montserrat_28, 0);
    setText(dc.big, n ? "ROLL" : "DICE");
    if (n) describe(t, sizeof t, false);
    else cpyStr(t, "tap a die, turn for more", sizeof t);
  }
  setText(dc.line, t);
  setColor(dc.big, rolled || n ? C_TXT : C_MUTED);
  setText(dc.hint, rolled && !dc.phase ? "tap to roll again" : "");
}

void showDice(bool fromMenu) {
  cur = Scr::Dice;
  newRoot();
  dc.fromMenu = fromMenu;
  dc.phase = 0;
  nt = 0;
  for (int k = 0; k < NBTN; k++) {
    float a = chipAngle(k) * DEG_TO_RAD;
    int x = (int)lroundf(CHIP_R * cosf(a)), y = (int)lroundf(CHIP_R * sinf(a));
    dc.chip[k] = roundBtn(root, x, y, CHIP, lv_color_hex(0x1A1A1A));
    if (k == I_BACK) {
      lv_obj_set_style_bg_color(dc.chip[k], lv_color_hex(0x2A2A2A), 0);
      label(dc.chip[k], &lv_font_montserrat_14, C_TXT, 0, -8, LV_SYMBOL_LEFT);
      label(dc.chip[k], &lv_font_montserrat_14, C_TXT, 0, 10, "Back");
      continue;
    }
    if (k == I_RESET) {
      lv_obj_set_style_bg_color(dc.chip[k], lv_color_hex(0x5A1E1E), 0);
      label(dc.chip[k], &lv_font_montserrat_14, C_TXT, 0, -8, LV_SYMBOL_REFRESH);
      label(dc.chip[k], &lv_font_montserrat_14, C_TXT, 0, 10, "Reset");
      continue;
    }
    char b[8];
    snprintf(b, sizeof b, "d%d", SIDES[k]);
    dc.name[k] = label(dc.chip[k], SIDES[k] >= 100 ? &lv_font_montserrat_14 : &lv_font_montserrat_20, C_MUTED, 0, -6, b);
    dc.cnt[k] = label(dc.chip[k], &lv_font_montserrat_14, C_ACCENT, 0, 16, "");
  }
  dc.hub = roundBtn(root, 0, 0, HUB, lv_color_hex(0x0C0C0C));
  lv_obj_set_style_border_width(dc.hub, 2, 0);
  lv_obj_set_style_border_color(dc.hub, lv_color_hex(0x2A2A2A), 0);
  dc.big = label(dc.hub, &lv_font_montserrat_28, C_TXT, 0, -22, "");
  dc.line = label(dc.hub, &lv_font_montserrat_14, C_MUTED, 0, 40, "");
  lv_obj_set_width(dc.line, 150);
  lv_obj_set_height(dc.line, 36);
  lv_label_set_long_mode(dc.line, LV_LABEL_LONG_DOT);
  dc.hint = label(dc.hub, &lv_font_montserrat_14, C_FAINT, 0, 70, "");
  diceRefresh();
}

static void changed() { dc.total = -1; diceRefresh(); }

static void setCount(int k, int v) {
  v = v < 0 ? 0 : v > DMAX ? DMAX : v;
  if (v == dc.count[k]) { haptic(Buzz::Edge); return; }
  dc.count[k] = v;
  haptic(Buzz::Tick);
  changed();
}

static const lv_img_dsc_t* dieImg(int k) {
  switch (SIDES[k]) {
    case 4: return &die_d4;
    case 6: return &die_d6;
    case 8: return &die_d8;
    case 12: return &die_d12;
    case 20: return &die_d20;
    default: return &die_d10;   // d10 and d100 share a shape
  }
}

static float frand(float a, float b) { return a + (b - a) * (esp_random() % 10001) / 10000.0f; }

static void tumbleShow(Tumble& t) {
  lv_obj_align(t.img, LV_ALIGN_CENTER, (int)lroundf(t.x), (int)lroundf(t.y));
  int ang = ((int)lroundf(t.a * 10)) % 3600;
  lv_img_set_angle(t.img, ang < 0 ? ang + 3600 : ang);
  int dy = SIDES[t.k] == 4 ? (int)(tSize * 0.12f) : 0;   // a triangle's middle sits low
  lv_obj_align(t.num, LV_ALIGN_CENTER, (int)lroundf(t.x), (int)lroundf(t.y) + dy);
  char b[6];
  snprintf(b, sizeof b, "%d", t.v);
  setText(t.num, b);
}

static void hubText(bool on) {
  for (lv_obj_t* o : {dc.big, dc.line, dc.hint})
    if (on) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void tumbleEnd() {   // the dice make way for the total
  for (int i = 0; i < nt; i++) { lv_obj_del(tb[i].img); lv_obj_del(tb[i].num); }
  nt = 0;
  dc.phase = 0;
  hubText(true);
  diceRefresh();
}

static void startRolling(uint32_t now) {
  if (!diceCount()) dc.count[dc.sel] = 1;   // nothing picked: roll one of the highlighted die
  int total = 0;
  for (int k = 0; k < ND; k++)
    for (int j = 0; j < dc.count[k]; j++) total += dc.res[k][j] = rollOne(k);
  dc.total = total;
  int n = diceCount() < MAXT ? diceCount() : MAXT;
  uint16_t zoom = n <= 2 ? 256 : n <= 4 ? 216 : n <= 7 ? 184 : 152;   // fewer dice, bigger dice
  tSize = 64.0f * zoom / 256;
  tLim = HUB / 2 - 6 - tSize / 2;
  nt = 0;
  for (int k = 0; k < ND && nt < MAXT; k++)
    for (int j = 0; j < dc.count[k] && nt < MAXT; j++) {
      Tumble& t = tb[nt++];
      t.k = k;
      t.v = dc.res[k][j];
      t.img = lv_img_create(dc.hub);
      lv_img_set_src(t.img, dieImg(k));
      lv_img_set_zoom(t.img, zoom);
      lv_img_set_antialias(t.img, true);
      lv_obj_set_style_img_recolor_opa(t.img, LV_OPA_COVER, 0);
      lv_obj_set_style_img_recolor(t.img, lv_color_mix(lv_color_hex(DCOL[k]), lv_color_black(), 185), 0);
      t.num = label(dc.hub, zoom >= 184 ? &lv_font_montserrat_20 : &lv_font_montserrat_14, C_TXT, 0, 0, "");
      // Thrown in from one side, spinning.
      float th = frand(0, 6.2832f), r = frand(0, tLim * 0.7f);
      t.x = r * cosf(th); t.y = r * sinf(th);
      float dir = frand(0, 6.2832f), sp = frand(0.28f, 0.48f);
      t.vx = sp * cosf(dir); t.vy = sp * sinf(dir);
      t.a = frand(0, 360); t.va = frand(0.5f, 1.2f) * (esp_random() & 1 ? 1 : -1);
      tumbleShow(t);
    }
  hubText(false);
  dc.phase = 1;
  dc.t0 = dc.lastStep = dc.lastFlick = now;
  haptic(Buzz::Press);
  diceRefresh();
}

static void tumbleStep(uint32_t now) {
  float dt = now - dc.lastStep;
  if (dt > 40) dt = 40;
  dc.lastStep = now;
  float drag = expf(-dt / 520.0f);
  bool bump = false, flick = now - dc.lastFlick >= FLICK_MS;
  if (flick) dc.lastFlick = now;
  for (int i = 0; i < nt; i++) {
    Tumble& t = tb[i];
    t.x += t.vx * dt; t.y += t.vy * dt; t.a += t.va * dt;
    float d = sqrtf(t.x * t.x + t.y * t.y);
    if (d > tLim) {   // off the rim of the centre
      float nx = t.x / d, ny = t.y / d, dot = t.vx * nx + t.vy * ny;
      if (dot > 0) { t.vx -= 1.8f * dot * nx; t.vy -= 1.8f * dot * ny; t.va = -t.va * 0.8f; bump = true; }
      t.x = nx * tLim; t.y = ny * tLim;
    }
  }
  for (int i = 0; i < nt; i++)   // and off each other
    for (int j = i + 1; j < nt; j++) {
      Tumble &p = tb[i], &q = tb[j];
      float dx = q.x - p.x, dy = q.y - p.y, d = sqrtf(dx * dx + dy * dy), min = tSize * 0.8f;
      if (d >= min || d < 0.01f) continue;
      float nx = dx / d, ny = dy / d, o = (min - d) / 2;
      p.x -= nx * o; p.y -= ny * o; q.x += nx * o; q.y += ny * o;
      float rv = (p.vx - q.vx) * nx + (p.vy - q.vy) * ny;
      if (rv > 0) { p.vx -= rv * nx; p.vy -= rv * ny; q.vx += rv * nx; q.vy += rv * ny; }
    }
  for (int i = 0; i < nt; i++) {
    Tumble& t = tb[i];
    t.vx *= drag; t.vy *= drag; t.va *= drag;
    if (flick) t.v = rollOne(t.k);
    tumbleShow(t);
  }
  if (bump && now - dc.lastBump > 80) { dc.lastBump = now; haptic(Buzz::Tick); }
}

static void land(uint32_t now) {   // show the real numbers; the dice turn square
  int i = 0;
  for (int k = 0; k < ND; k++)
    for (int j = 0; j < dc.count[k] && i < nt; j++) tb[i++].v = dc.res[k][j];
  for (i = 0; i < nt; i++) {
    float a = fmodf(tb[i].a, 360.0f);
    tb[i].a0 = a > 180 ? a - 360 : a < -180 ? a + 360 : a;
    tumbleShow(tb[i]);
  }
  dc.phase = 2;
  dc.t0 = now;
  haptic(Buzz::Long);
}

void diceTick(uint32_t now) {
  if (dc.phase == 1) {
    if (now - dc.t0 >= TUMBLE_MS) land(now);
    else tumbleStep(now);
  } else if (dc.phase == 2) {
    uint32_t e = now - dc.t0;
    if (e >= LAND_MS) { tumbleEnd(); return; }
    float f = e >= SETTLE_MS ? 0 : 1.0f - (float)e / SETTLE_MS;
    for (int i = 0; i < nt; i++) { tb[i].a = tb[i].a0 * f * f; tumbleShow(tb[i]); }
  }
}

void diceKnob(int d) {
  if (dc.phase) return;
  setCount(dc.sel, dc.count[dc.sel] + d);
}

static void diceBack() {
  haptic(Buzz::Long);
  if (dc.fromMenu) showMenu(); else showStart();
}

void diceGesture(const GestEvt& e, uint32_t now) {
  if (isBack(e)) { diceBack(); return; }
  if (e.g != Gest::Tap || dc.phase == 1) return;
  if (dc.phase == 2) { tumbleEnd(); return; }   // seen them: straight to the total
  if (touchDist(e.x, e.y) < HUB / 2) { startRolling(now); return; }
  int k = nearestAngle(touchAngle(e.x, e.y), NBTN, chipAngle);
  if (k == I_BACK) { diceBack(); return; }
  if (k == I_RESET) {
    bool any = diceCount() || dc.total >= 0;
    memset(dc.count, 0, sizeof dc.count);
    haptic(any ? Buzz::Press : Buzz::Edge);
    changed();
    return;
  }
  if (k != dc.sel) {   // pick it; a die nobody had picked gets one
    dc.sel = k;
    haptic(Buzz::Press);
    if (!dc.count[k]) { dc.count[k] = 1; changed(); }
    else diceRefresh();
    return;
  }
  setCount(k, dc.count[k] + 1);   // tapping the picked die again adds another
}
