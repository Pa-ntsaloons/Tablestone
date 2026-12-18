// The game screen. All-players view ("arena"): a wedge per seat around a centre hub that shows the selected
// player or whose turn it is. Single-player view ("solo"): one big number. Overlays (counter ring, damage
// panel) live in their own files.
#include "ui_internal.h"
#include "esp_heap_caps.h"
#include "hw/power.h"

GameView gv;

static struct {
  // arena
  lv_obj_t* wedge[MAXP];
  lv_obj_t* seat[MAXP];        // canvas (an lv_img) so it can be rotated to face its seat
  lv_color_t* seatBuf[MAXP];
  char seatKey[MAXP][96];
  int seatW, seatH;
  lv_obj_t* hub;
  lv_obj_t* hubC;              // hub text, drawn on a canvas so it can turn toward the focus player
  char hubKey[96];
  int hubAngle;                // tenths of a degree, as lv_img uses
  lv_obj_t* ptr;               // little arrow on the hub's rim pointing at the focus player
  int ptrAngle;
  lv_color_t ptrCol;
  // solo
  lv_obj_t* ring; lv_obj_t* prog;
  lv_obj_t* name; lv_obj_t* num; lv_obj_t* delta; lv_obj_t* tgt; lv_obj_t* aux; lv_obj_t* info;
  lv_obj_t* dot[MAXP];
} gs;

static struct { bool on; uint8_t winner; uint32_t lastTickSeat; } roll;
static bool pendingRoll = false;
static uint32_t hubTapMs = 0;   // first tap of a possible double tap on the hub

// ---------------------------------------------------------------- players & seats
bool mine(int i) { return !S->seatMask || ((S->seatMask >> i) & 1); }

int firstMine() {
  if (!S->seatMask) return -1;
  for (int i = 0; i < G->s.nPlayers; i++) if ((S->seatMask >> i) & 1) return i;
  return -1;
}

void displayName(int i, char* out, int n) {
  if (G->s.p[i].name[0]) snprintf(out, n, "%s", G->s.p[i].name);
  else snprintf(out, n, "PLAYER %d", i + 1);
}

// LVGL degrees (0 = 3 o'clock, clockwise). Seats go evenly around; this dial's own seat sits at the bottom.
float seatAngle(int i, int n) {
  int off = firstMine() < 0 ? 0 : firstMine();
  return 90.0f + ((i - off + n) % n) * 360.0f / n;
}
static float seatAngleK(int k) { return seatAngle(k, G->s.nPlayers); }

int seatFacing(int i) {
  int a = (int)lroundf(seatAngle(i, G->s.nPlayers) - 90.0f);
  return (a % 360 + 360) % 360;
}

static void subText(int i, char* out, int n) {
  const PresetDef& P = G->preset();
  const Player& p = G->s.p[i];
  out[0] = 0;
  int len = 0;
  auto add = [&](const char* s) { len += snprintf(out + len, n - len, "%s%s", len ? "  " : "", s); };
  char t[24];
  if (G->isWinner(i)) add("WIN");
  else if (G->isOut(i)) add("OUT");
  if (G->s.monarch == i) add("MONARCH");
  if ((P.flags & PF_POISON) && p.poison) { snprintf(t, sizeof t, "PSN %d", p.poison); add(t); }
  if (P.flags & PF_CMD) {
    int mx = 0;
    for (int j = 0; j < MAXP; j++) mx = max(mx, (int)max(p.cmd[j][0], p.cmd[j][1]));
    if (mx) { snprintf(t, sizeof t, "CMD %d", mx); add(t); }
  }
}

void fmtDelta(char* b, int n, int d) { snprintf(b, n, d > 0 ? "+%d" : "%d", d); }

int pendingDelta(uint8_t pl, uint8_t field, uint32_t now) {
  const Event* e = G->lastEvent();
  if (!e || !G->lastIsFresh(now) || e->player != pl || e->field != field) return 0;
  return e->delta;
}

// A joined dial that has lost its table says so where the status line would be.
static const char* linkProblem() {
  if (link_mode() != LINK_JOIN || link_connected()) return nullptr;
  return link_join_state() == JS_REJECTED ? "WRONG PIN" : link_join_state() == JS_SCANNING ? "NOT JOINED" : "NO HOST";
}
static const char* dayNightText() { return G->s.dayNight == 1 ? "DAY" : "NIGHT"; }

// ---------------------------------------------------------------- turns
// The hub and its arrow follow whose turn it is (shared by every linked dial); without turns, the selection.
bool turnsOn() { return G->s.turn != NOBODY && G->s.turn < G->s.nPlayers; }
static uint8_t focusP() { return turnsOn() ? G->s.turn : G->s.sel; }

// Game over: one player left standing (or someone reached a count-up goal). Returns the winner or NOBODY.
static uint8_t gameWinner() {
  int n = G->s.nPlayers;
  if (n < 2) return NOBODY;
  int alive = 0; uint8_t last = NOBODY;
  for (int i = 0; i < n; i++) {
    if (G->isWinner(i)) return i;
    if (!G->isOut(i)) { alive++; last = i; }
  }
  return alive == 1 ? last : NOBODY;
}

// Pass the turn to the next player still in (any dial may do it; the host keeps everyone in step).
void passTurn(uint32_t now) {
  if (!turnsOn()) return;
  uint8_t prev = G->s.turn;
  G->passTurn(now);
  link_local_turn(prev, 2, now);
  haptic(Buzz::Long);
}

// ---------------------------------------------------------------- hub + arrow
constexpr int HUB_W = 92, HUB_H = 88;
static const lv_color_t HUB_BG = LV_COLOR_MAKE(0x0C, 0x0C, 0x0C);
constexpr int PTR_R = 53, PTR_S = 18;

// With "Face seats" on, the hub turns so its text reads upright for the focus player.
static int hubTargetAngle() {
  if (!S->faceText || G->s.nPlayers < 2) return 0;
  return seatFacing(focusP()) * 10;
}
static int ptrTargetAngle() { return G->s.nPlayers < 2 ? 0 : seatFacing(focusP()) * 10; }

// Arrow: a small triangle drawn fresh on a tiny canvas that travels round the inside of the hub's rim.
static void placePtr(int a) {
  float r = (a / 10.0f + 90.0f) * DEG_TO_RAD;    // angle 0 = pointing down (towards the bottom seat)
  float ux = cosf(r), uy = sinf(r);
  int cx = LCD_W / 2 + (int)lroundf(PTR_R * ux), cy = LCD_H / 2 + (int)lroundf(PTR_R * uy);
  lv_obj_set_pos(gs.ptr, cx - PTR_S / 2, cy - PTR_S / 2);
  lv_canvas_fill_bg(gs.ptr, HUB_BG, LV_OPA_COVER);
  float h = PTR_S / 2.0f;
  lv_point_t pts[3] = {
    {(lv_coord_t)lroundf(h + 8 * ux), (lv_coord_t)lroundf(h + 8 * uy)},                    // tip, pointing out
    {(lv_coord_t)lroundf(h - 5 * ux - 7 * uy), (lv_coord_t)lroundf(h - 5 * uy + 7 * ux)},
    {(lv_coord_t)lroundf(h - 5 * ux + 7 * uy), (lv_coord_t)lroundf(h - 5 * uy - 7 * ux)},
  };
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = gs.ptrCol;
  d.bg_opa = LV_OPA_COVER;
  lv_canvas_draw_polygon(gs.ptr, pts, 3, &d);
}

static void hubAnimCb(void* obj, int32_t v) {
  int a = ((v % 3600) + 3600) % 3600;
  if (obj == gs.ptr) {
    gs.ptrAngle = a; placePtr(a);
    if (roll.on) {   // click as the spinning arrow passes each seat
      int seat = nearestAngle(a / 10.0f + 90.0f, G->s.nPlayers, seatAngleK);
      if ((uint32_t)seat != roll.lastTickSeat) { roll.lastTickSeat = seat; haptic(Buzz::Tick); }
    }
  }
  else { gs.hubAngle = a; lv_img_set_angle((lv_obj_t*)obj, a); }
}

static void turnTo(lv_obj_t* obj, int from, int target) {
  if (!obj || target == from) return;
  int diff = target - from;
  if (diff > 1800) diff -= 3600;
  if (diff < -1800) diff += 3600;          // the short way round
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, obj);
  lv_anim_set_exec_cb(&a, hubAnimCb);
  lv_anim_set_values(&a, from, from + diff);
  lv_anim_set_time(&a, 260);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_del(obj, hubAnimCb);
  lv_anim_start(&a);
}

static void hubTurn() {
  turnTo(gs.hubC, gs.hubAngle, hubTargetAngle());
  if (!roll.on) turnTo(gs.ptr, gs.ptrAngle, ptrTargetAngle());
}

static void drawHub(const char* top, lv_color_t topC, const char* mid, lv_color_t midC, const char* bot) {
  char key[96];
  snprintf(key, sizeof key, "%s|%04x|%s|%04x|%s", top, topC.full, mid, midC.full, bot);
  if (!strcmp(key, gs.hubKey)) return;
  strcpy(gs.hubKey, key);
  lv_obj_t* c = gs.hubC;
  lv_canvas_fill_bg(c, HUB_BG, LV_OPA_COVER);
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.align = LV_TEXT_ALIGN_CENTER;
  d.font = &lv_font_montserrat_14; d.color = topC;
  char t[PNAME_LEN + 12];
  cpyStr(t, top, sizeof t - 2);
  fitText(t, d.font, HUB_W - 2);
  lv_canvas_draw_text(c, 0, 0, HUB_W, &d, t);
  d.font = &lv_font_montserrat_28; d.color = midC;
  lv_canvas_draw_text(c, 0, 17, HUB_W, &d, mid);
  d.font = &lv_font_montserrat_14; d.color = C_MUTED;
  if (bot[0]) lv_canvas_draw_text(c, 0, 51, HUB_W, &d, bot);
  lv_canvas_draw_text(c, 0, 70, HUB_W, &d, LV_SYMBOL_LIST);   // menu affordance: tap the hub
}

// ---------------------------------------------------------------- roll for first player
// The roll lands: the host (or a lone dial) starts the turns; joined dials show it now and the host's
// snapshot confirms it a moment later.
static void rollSettle(uint32_t now) {
  roll.on = false;
  G->startTurns(roll.winner, now);
  if (link_mode() != LINK_JOIN) link_local_turn(roll.winner, 1, now);
}

static void rollDone(lv_anim_t*) {
  uint32_t now = millis();
  rollSettle(now);
  haptic(Buzz::Long);
  if (cur == Scr::Game) refreshGame(now);
}

// The arrow spins a few times and slows onto the winner (on every dial at the table at once).
static void spinTo(uint8_t winner) {
  if (!gs.ptr || winner >= G->s.nPlayers) return;
  roll.winner = winner;
  roll.on = true;
  roll.lastTickSeat = 0xFF;
  int target = seatFacing(roll.winner) * 10;
  int diff = ((target - gs.ptrAngle) % 3600 + 3600) % 3600;
  lv_anim_t an;
  lv_anim_init(&an);
  lv_anim_set_var(&an, gs.ptr);
  lv_anim_set_exec_cb(&an, hubAnimCb);
  lv_anim_set_values(&an, gs.ptrAngle, gs.ptrAngle + 3 * 3600 + diff);
  lv_anim_set_time(&an, 2600);
  lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
  lv_anim_set_ready_cb(&an, rollDone);
  lv_anim_del(gs.ptr, hubAnimCb);
  lv_anim_start(&an);
}

// Roll for who goes first: pick a random player still in. A joined dial asks the host, which announces the
// roll to every dial (this one included), so they all spin together.
void startRoll() {
  if (!gs.ptr || G->s.nPlayers < 2 || roll.on) return;
  uint8_t alive[MAXP]; int na = 0;
  for (int i = 0; i < G->s.nPlayers; i++) if (!G->isOut(i)) alive[na++] = i;
  if (!na) return;
  uint8_t w = alive[esp_random() % na];
  if (link_roll(w)) spinTo(w);
}

void setPendingRoll(bool on) { pendingRoll = on; }

// ---------------------------------------------------------------- drag arrow (attacker -> target)
// Drawn live while the finger moves in the all-players view.
static lv_obj_t* arrowBg = nullptr;
static lv_obj_t* arrowFg = nullptr;
static lv_point_t arrowPts[5];
static int8_t arrowFrom = -1, arrowTgt = -1;   // arrowTgt: seat, -1 none, ALL_TGT = every opponent
constexpr int8_t ALL_TGT = -2;

static lv_obj_t* mkArrowLine(int w, lv_color_t c) {
  lv_obj_t* l = lv_line_create(root);
  lv_obj_set_pos(l, 0, 0);
  lv_obj_set_style_line_width(l, w, 0);
  lv_obj_set_style_line_rounded(l, true, 0);
  lv_obj_set_style_line_color(l, c, 0);
  lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
  return l;
}

static bool arrowShowing() { return arrowFg && !lv_obj_has_flag(arrowFg, LV_OBJ_FLAG_HIDDEN); }

static void arrowHide() {
  if (!arrowShowing()) return;
  lv_obj_add_flag(arrowFg, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(arrowBg, LV_OBJ_FLAG_HIDDEN);
  arrowFrom = arrowTgt = -1;
}

// Seat under a point in the all-players view, or -1 for the hub.
static int arenaHit(int16_t x, int16_t y) {
  if (touchDist(x, y) < 70) return -1;
  return nearestAngle(touchAngle(x, y), G->s.nPlayers, seatAngleK);
}

// Finger moving on the all-players view: draw an arrow from the starting seat to the finger.
static void gameMove(const GestEvt& e, uint32_t now) {
  if (gv.view != View::Arena || ringOpen() || damageOpen() || !arrowFg) return;
  int a = arenaHit(e.ex, e.ey);
  if (a < 0) return;
  int dx = e.x - e.ex, dy = e.y - e.ey;
  if (dx * dx + dy * dy < 30 * 30) return;
  int h = arenaHit(e.x, e.y);
  int b = h < 0 ? ALL_TGT : (h == a ? -1 : h);   // centre = everyone else
  // shaft + two head strokes, drawn as one polyline: start -> tip -> wing -> tip -> wing
  float ang = atan2f((float)dy, (float)dx);
  const float head = 24, spread = 0.5f;
  arrowPts[0] = {e.ex, e.ey};
  arrowPts[1] = {e.x, e.y};
  arrowPts[2] = {(lv_coord_t)(e.x - head * cosf(ang - spread)), (lv_coord_t)(e.y - head * sinf(ang - spread))};
  arrowPts[3] = {e.x, e.y};
  arrowPts[4] = {(lv_coord_t)(e.x - head * cosf(ang + spread)), (lv_coord_t)(e.y - head * sinf(ang + spread))};
  lv_line_set_points(arrowBg, arrowPts, 5);
  lv_line_set_points(arrowFg, arrowPts, 5);
  lv_obj_set_style_line_color(arrowFg, b != -1 ? C_TXT : C_MUTED, 0);
  lv_obj_clear_flag(arrowBg, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(arrowFg, LV_OBJ_FLAG_HIDDEN);
  if (b != arrowTgt) {
    arrowTgt = b;
    arrowFrom = a;
    if (b != -1) haptic(Buzz::Tick);
    refreshGame(now);
  }
  arrowFrom = a;
}

// ---------------------------------------------------------------- arena (all players)
static void buildArena() {
  int n = G->s.nPlayers;
  float half = 180.0f / n;
  gs.seatW = n >= 5 ? 96 : 136;
  gs.seatH = n >= 5 ? 72 : 92;
  for (int i = 0; i < n; i++) {
    float th = seatAngle(i, n);
    int a0 = (int)lroundf(th - half + 1.5f), a1 = (int)lroundf(th + half - 1.5f);
    gs.wedge[i] = n == 1 ? arc(root, 360, 110, pdim(i), 0, 360)
                         : arc(root, 360, 110, pdim(i), (a0 + 720) % 360, (a1 + 720) % 360);
  }
  for (int i = 0; i < n; i++) {
    float th = seatAngle(i, n);
    float r = n >= 5 ? 130.0f : 122.0f;
    int cx = (int)lroundf(r * cosf(th * DEG_TO_RAD)), cy = (int)lroundf(r * sinf(th * DEG_TO_RAD));
    if (!gs.seatBuf[i]) gs.seatBuf[i] = psramCanvas(136, 92);
    lv_obj_t* c = lv_canvas_create(root);
    lv_canvas_set_buffer(c, gs.seatBuf[i], gs.seatW, gs.seatH, LV_IMG_CF_TRUE_COLOR);
    lv_obj_align(c, LV_ALIGN_CENTER, cx, cy);
    lv_img_set_pivot(c, gs.seatW / 2, gs.seatH / 2);
    lv_img_set_antialias(c, true);
    if (S->faceText) lv_img_set_angle(c, seatFacing(i) * 10);
    gs.seat[i] = c;
    gs.seatKey[i][0] = 0;
  }
  gs.hub = box(root);
  lv_obj_set_size(gs.hub, 136, 136);
  lv_obj_center(gs.hub);
  lv_obj_set_style_radius(gs.hub, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(gs.hub, lv_color_hex(0x0C0C0C), 0);
  lv_obj_set_style_bg_opa(gs.hub, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(gs.hub, 3, 0);
  // Fits inside the hub's ring at any angle (half-diagonal < inner radius).
  static lv_color_t* hubBuf = nullptr;
  if (!hubBuf) hubBuf = psramCanvas(HUB_W, HUB_H);
  gs.hubC = lv_canvas_create(gs.hub);
  lv_canvas_set_buffer(gs.hubC, hubBuf, HUB_W, HUB_H, LV_IMG_CF_TRUE_COLOR);
  lv_obj_center(gs.hubC);
  lv_img_set_pivot(gs.hubC, HUB_W / 2, HUB_H / 2);
  lv_img_set_antialias(gs.hubC, true);
  gs.hubKey[0] = 0;
  gs.hubAngle = hubTargetAngle();
  lv_img_set_angle(gs.hubC, gs.hubAngle);
  // Arrow just inside the hub's rim (clear of the seat names); it pivots around the dial's centre.
  static lv_color_t ptrBuf[LV_CANVAS_BUF_SIZE_TRUE_COLOR(PTR_S, PTR_S) / sizeof(lv_color_t) + 1];
  gs.ptr = lv_canvas_create(root);
  lv_canvas_set_buffer(gs.ptr, ptrBuf, PTR_S, PTR_S, LV_IMG_CF_TRUE_COLOR);
  gs.ptrCol = pcol(G->s.sel);
  if (G->s.nPlayers < 2) lv_obj_add_flag(gs.ptr, LV_OBJ_FLAG_HIDDEN);
  gs.ptrAngle = ptrTargetAngle();
  placePtr(gs.ptrAngle);
  arrowBg = mkArrowLine(16, lv_color_black());   // dark outline so the arrow reads on any colour
  arrowFg = mkArrowLine(8, C_TXT);
}

// Draw one seat's number into its canvas; skipped when nothing changed.
static void drawSeat(int i, lv_color_t bg, lv_color_t fg, const lv_font_t* f, const char* name, const char* num,
                     const char* sub) {
  char key[96];
  snprintf(key, sizeof key, "%s|%s|%s|%04x|%04x|%p", name, num, sub, bg.full, fg.full, (const void*)f);
  if (!strcmp(key, gs.seatKey[i])) return;
  strcpy(gs.seatKey[i], key);
  lv_obj_t* c = gs.seat[i];
  // Wide numbers (e.g. 200+) drop to the smaller digits instead of wrapping onto two lines.
  lv_point_t sz;
  lv_txt_get_size(&sz, num, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  if (sz.x > gs.seatW - 6 && f != &font_num40) {
    f = &font_num58;
    lv_txt_get_size(&sz, num, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (sz.x > gs.seatW - 6) f = &font_num40;
  }
  lv_canvas_fill_bg(c, bg, LV_OPA_COVER);
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.font = f; d.color = fg; d.align = LV_TEXT_ALIGN_CENTER;
  int fh = lv_font_get_line_height(f);
  lv_canvas_draw_text(c, 0, 16 + (gs.seatH - 32 - fh) / 2, gs.seatW, &d, num);
  d.font = &lv_font_montserrat_14;
  // A name too wide for the seat loses letters off the end ("Maximilia..") rather than wrapping onto the number.
  char nm[PNAME_LEN + 4];
  cpyStr(nm, name, sizeof nm);
  fitText(nm, d.font, gs.seatW - 4);
  lv_canvas_draw_text(c, 0, 0, gs.seatW, &d, nm);
  if (sub[0]) lv_canvas_draw_text(c, 0, gs.seatH - 17, gs.seatW, &d, sub);
}

static void refreshArena(uint32_t now) {
  int n = G->s.nPlayers, sel = G->s.sel;
  char b[48], sub[48];
  for (int i = 0; i < n; i++) {
    bool out = G->isOut(i);
    // Brightness tells you whose is whose: selected > this dial's players > other dials' players.
    bool hit = i == arrowTgt || (arrowTgt == ALL_TGT && i != arrowFrom && !out);
    lv_color_t wc = out ? C_OUT : (i == sel || hit) ? pcol(i) : mine(i) ? pdim(i) : pfaint(i);
    if (lv_obj_get_style_arc_color(gs.wedge[i], LV_PART_MAIN).full != wc.full)
      lv_obj_set_style_arc_color(gs.wedge[i], wc, LV_PART_MAIN);
    int v = G->s.p[i].life;
    snprintf(b, sizeof b, "%d", v);
    subText(i, sub, sizeof sub);
    uint8_t own = link_owner(i);
    if (own && !(S->seatMask && mine(i))) {
      int l = strlen(sub);
      const char* dn = link_owner_name(i);
      if (dn) snprintf(sub + l, sizeof sub - l, "%s%s", l ? "  " : "", dn);
      else snprintf(sub + l, sizeof sub - l, "%sDIAL %c", l ? "  " : "", 'A' + own - 1);
    }
    char nmb[PNAME_LEN + 8];
    displayName(i, nmb, sizeof nmb);
    drawSeat(i, wc, out ? C_FAINT : (mine(i) ? C_TXT : lv_color_hex(0xB0B0B0)), n >= 5 ? &font_num40 : numFont(v, false),
             nmb, b, sub);
  }
  uint8_t fp = focusP();
  char top[PNAME_LEN + 8], mid[16];
  displayName(fp, top, sizeof top);
  int pd = pendingDelta(sel, F_LIFE, now);
  lv_color_t midC = C_TXT;
  uint8_t win = (roll.on || pd) ? NOBODY : gameWinner();
  bool turnView = turnsOn() && !roll.on && !pd && win == NOBODY;
  if (win != NOBODY) { displayName(win, top, sizeof top); snprintf(mid, sizeof mid, "WINS"); fp = win; }
  else if (roll.on) { snprintf(top, sizeof top, "ROLLING"); snprintf(mid, sizeof mid, "..."); fp = sel; }
  else if (pd) { fmtDelta(mid, sizeof mid, pd); midC = pd > 0 ? C_UP : C_DOWN; displayName(sel, top, sizeof top); fp = sel; }
  else if (turnView && G->timerHidden()) snprintf(mid, sizeof mid, "%d", G->s.p[fp].life);   // turns without a clock
  else if (turnView) {   // whose turn, how long it has run (red past the limit)
    uint32_t t = G->turnSecs();
    snprintf(mid, sizeof mid, "%lu:%02lu", (unsigned long)(t / 60), (unsigned long)(t % 60));
    if (G->turnLimit() && t >= G->turnLimit() * 60u) midC = C_DOWN;
  } else snprintf(mid, sizeof mid, "%d", G->s.p[sel].life);
  if (lv_obj_get_style_border_color(gs.hub, 0).full != pcol(fp).full)
    lv_obj_set_style_border_color(gs.hub, pcol(fp), 0);
  // Bottom line, most important first.
  if (const char* lp = linkProblem()) snprintf(b, sizeof b, "%s", lp);
  else if (pendingRoll && !link_table_ready()) snprintf(b, sizeof b, "WAITING...");   // other dials naming players
  else if (win != NOBODY) snprintf(b, sizeof b, "%s", link_mode() == LINK_JOIN ? "GAME OVER" : "TAP: PLAY AGAIN");
  else if (!power_external() && power_pct() <= 10) battText(b, sizeof b);
  else if (turnView && G->s.dayNight) snprintf(b, sizeof b, "R%u  %s", G->s.turnNum, dayNightText());
  else if (turnView) snprintf(b, sizeof b, "ROUND %u", G->s.turnNum);
  else if (G->s.dayNight) snprintf(b, sizeof b, "%s", dayNightText());
  else battText(b, sizeof b);
  drawHub(top, pcol(fp), mid, midC, b);
  lv_color_t pc = roll.on ? C_TXT : pcol(focusP());
  if (gs.ptrCol.full != pc.full) { gs.ptrCol = pc; placePtr(gs.ptrAngle); }
  hubTurn();
}

// ---------------------------------------------------------------- solo (one player, big number)
static void buildSolo() {
  int n = G->s.nPlayers;
  gs.ring = arc(root, 360, 10, pcol(0), 0, 360);
  gs.prog = lv_arc_create(root);
  lv_obj_clear_flag(gs.prog, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(gs.prog, 326, 326);
  lv_obj_center(gs.prog);
  lv_arc_set_rotation(gs.prog, 270);
  lv_arc_set_bg_angles(gs.prog, 0, 360);
  lv_arc_set_range(gs.prog, 0, 1000);
  lv_obj_set_style_arc_width(gs.prog, 8, LV_PART_MAIN);
  lv_obj_set_style_arc_color(gs.prog, lv_color_hex(0x1A1A1A), LV_PART_MAIN);
  lv_obj_set_style_arc_width(gs.prog, 8, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(gs.prog, true, LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(gs.prog, LV_OPA_TRANSP, LV_PART_KNOB);
  lv_obj_set_style_pad_all(gs.prog, 0, LV_PART_KNOB);

  gs.info = label(root, &lv_font_montserrat_14, C_MUTED, 0, -132);
  gs.name = label(root, &lv_font_montserrat_20, C_TXT, 0, -104);
  gs.delta = label(root, &lv_font_montserrat_28, C_UP, 0, -66);
  gs.num = label(root, &font_num120, C_TXT, 0, 4);
  gs.tgt = label(root, &lv_font_montserrat_20, C_MUTED, 0, 66);
  gs.aux = label(root, &lv_font_montserrat_14, C_MUTED, 0, 90);
  for (int i = 0; i < n; i++) {
    lv_obj_t* d = box(root);
    lv_obj_set_size(d, 12, 12);
    lv_obj_set_style_radius(d, 6, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_align(d, LV_ALIGN_CENTER, (int)((i - (n - 1) / 2.0f) * 22), 116);
    gs.dot[i] = d;
  }
  label(root, &lv_font_montserrat_20, C_MUTED, 0, 146, LV_SYMBOL_LIST);   // menu: tap bottom
}

static void refreshSolo(uint32_t now) {
  int n = G->s.nPlayers, sel = G->s.sel;
  const PresetDef& P = G->preset();
  char b[48];
  bool out = G->isOut(sel);
  lv_color_t c = out ? C_OUT : pcol(sel);
  if (lv_obj_get_style_arc_color(gs.ring, LV_PART_MAIN).full != c.full) {
    lv_obj_set_style_arc_color(gs.ring, c, LV_PART_MAIN);
    lv_obj_set_style_arc_color(gs.prog, c, LV_PART_INDICATOR);
  }
  int life = G->s.p[sel].life;
  int full = (P.flags & PF_COUNTUP) ? P.maxV : G->s.start;
  int pr = full > 0 ? life * 1000L / full : 0;
  pr = pr < 0 ? 0 : pr > 1000 ? 1000 : pr;
  if (lv_arc_get_value(gs.prog) != pr) lv_arc_set_value(gs.prog, pr);
  displayName(sel, b, sizeof b);
  setText(gs.name, b);
  setColor(gs.name, pcol(sel));
  snprintf(b, sizeof b, "%d", life);
  setFont(gs.num, numFont(life, true));
  setText(gs.num, b);
  setColor(gs.num, out ? C_FAINT : C_TXT);
  int pd = pendingDelta(sel, F_LIFE, now);
  if (pd) { fmtDelta(b, sizeof b, pd); setColor(gs.delta, pd > 0 ? C_UP : C_DOWN); } else b[0] = 0;
  setText(gs.delta, b);
  setText(gs.tgt, P.mainLabel);
  subText(sel, b, sizeof b);
  setText(gs.aux, b[0] ? b : "tap for counters");
  if (const char* lp = linkProblem()) snprintf(b, sizeof b, "%s", lp);
  else if (G->s.dayNight) snprintf(b, sizeof b, "%s", dayNightText());
  else battText(b, sizeof b);
  setText(gs.info, b);
  for (int i = 0; i < n; i++) {
    lv_color_t dc = i == sel ? C_TXT : (G->isOut(i) ? C_OUT : pdim(i));
    if (lv_obj_get_style_bg_color(gs.dot[i], 0).full != dc.full) lv_obj_set_style_bg_color(gs.dot[i], dc, 0);
  }
}

// ---------------------------------------------------------------- screen
void refreshGame(uint32_t now) {
  if (damageOpen()) refreshDamage();
  else if (ringOpen()) refreshRing(now);
  else if (gv.view == View::Arena) refreshArena(now);
  else refreshSolo(now);
}

void showGame() {
  if (roll.on) {   // screen rebuilt mid-spin: settle the roll now
    lv_anim_del(gs.ptr, hubAnimCb);
    rollSettle(millis());
  }
  cur = Scr::Game;
  if (G->s.sel >= G->s.nPlayers) G->s.sel = 0;
  if (!mine(G->s.sel) && firstMine() >= 0) G->s.sel = firstMine();
  ringForget();
  damageForget();
  arrowFg = arrowBg = nullptr;
  arrowFrom = arrowTgt = -1;
  newRoot();
  if (G->s.nPlayers == 1) gv.view = View::Solo;
  gv.field = F_LIFE;
  if (gv.view == View::Arena) buildArena(); else buildSolo();
  refreshGame(millis());
  // New game: who goes first? Once every joined dial has named its players (see gameTick), or now.
  if (pendingRoll && gv.view == View::Arena && link_table_ready()) { pendingRoll = false; startRoll(); }
}

void selectPlayer(int i) {
  int n = G->s.nPlayers;
  i = (i % n + n) % n;
  if (!mine(i)) return;   // other dials' players are view-only here
  if (i == G->s.sel) return;
  G->s.sel = i;
  G->seal();
  gv.field = F_LIFE;
  G->dirty = true;
}

void gameKnob(int d, uint32_t now) {
  if (damageOpen()) { damageKnob(d, now); return; }
  uint8_t sel = G->s.sel;
  const PresetDef& P = G->preset();
  int step = 1;
  if (gv.field == F_LIFE) {
    step = G->s.step;
    if (P.fastStep > step && now - lastDetentMs < 45) step = P.fastStep;
  }
  bool wasOut = G->isOut(sel);
  int applied = G->adjust(sel, gv.field, d * step, now);
  gv.fieldTouchedMs = now;
  if (!applied) { haptic(Buzz::Edge); return; }
  link_local_change(sel, gv.field, applied, now);
  if (!wasOut && G->isOut(sel)) haptic(Buzz::Alert);
  else if (G->isWinner(sel)) haptic(Buzz::Alert);
  else haptic(Buzz::Tick);
  refreshGame(now);
}

void gamePointer(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Move) { gameMove(e, now); return; }
  if (arrowShowing()) {   // the finger left the screen (or did something else): the drag arrow goes
    arrowHide();
    refreshGame(now);
  }
  if (damageOpen()) damagePointer(e, now);
}

// Tap on the all-players view.
static void arenaTap(const GestEvt& e, uint32_t now) {
  int h = arenaHit(e.x, e.y);
  if (h < 0) {   // the hub
    if (pendingRoll) { pendingRoll = false; haptic(Buzz::Press); startRoll(); }   // don't wait for the other dials
    else if (roll.on) haptic(Buzz::Edge);
    else if (gameWinner() != NOBODY && link_mode() != LINK_JOIN) showPlayAgain(now);   // straight to "Play again?"
    else if (turnsOn()) {   // single tap: pass the turn (after a short wait, see gameTick); double tap: menu
      if (hubTapMs && now - hubTapMs < 350) { hubTapMs = 0; haptic(Buzz::Press); showMenu(); }
      else hubTapMs = now;
    } else { haptic(Buzz::Press); showMenu(); }
    return;
  }
  if (!mine(h)) { haptic(Buzz::Edge); return; }   // other dials' players are view-only here
  // Double tap a seat for its counter ring: a single tap (or a short slip while dragging an arrow) only
  // selects, so the ring never opens by accident.
  static uint32_t lastTapMs = 0;
  static int lastTapSeat = -1;
  bool dbl = h == lastTapSeat && now - lastTapMs < 450;
  lastTapSeat = dbl ? -1 : h;
  lastTapMs = now;
  if (dbl) { selectPlayer(h); haptic(Buzz::Press); openRing(now); }
  else if (h != G->s.sel) { selectPlayer(h); haptic(Buzz::Press); refreshGame(now); }
  else haptic(Buzz::Tick);
}

void gameGesture(const GestEvt& e, uint32_t now) {
  if (damageOpen()) {
    damageGesture(e, now);
    if (!damageOpen() && cur == Scr::Game) refreshGame(now);
    return;
  }
  // Drag from one colour to another = that player deals damage to the other.
  bool swipe = e.g == Gest::SwipeL || e.g == Gest::SwipeR || e.g == Gest::SwipeU || e.g == Gest::SwipeD;
  if (gv.view == View::Arena && swipe) {
    int a = arenaHit(e.x, e.y), b = arenaHit(e.ex, e.ey);
    if (a >= 0 && b < 0 && G->s.nPlayers > 1) {          // dragged into the centre: hit every opponent
      if (mine(a)) { haptic(Buzz::Press); openDamage(a, TGT_ALL, now); }
      else haptic(Buzz::Edge);
      return;
    }
    if (a >= 0 && b >= 0 && a != b) {
      if (mine(a) || mine(b)) { haptic(Buzz::Press); openDamage(a, b, now); }
      else haptic(Buzz::Edge);
      return;
    }
  }
  if (ringOpen()) {
    ringGesture(e, now);
    if (!ringOpen() && cur == Scr::Game) refreshGame(now);   // the tap may have left the game screen (NAME)
    return;
  }
  switch (e.g) {
    case Gest::Tap:
      if (gv.view == View::Arena) arenaTap(e, now);
      else {
        haptic(Buzz::Press);
        if (e.y > 300) showMenu(); else openRing(now);
      }
      break;
    case Gest::SwipeL:
    case Gest::SwipeR:
      if (G->s.nPlayers > 1) {   // next/previous player this dial controls
        int n = G->s.nPlayers, dir = e.g == Gest::SwipeL ? 1 : -1, j = G->s.sel;
        for (int k = 0; k < n; k++) { j = (j + dir + n) % n; if (mine(j)) break; }
        if (j != G->s.sel) { selectPlayer(j); haptic(Buzz::Press); refreshGame(now); }
      }
      break;
    case Gest::SwipeU:
    case Gest::SwipeD:
      if (G->s.nPlayers > 1) {
        gv.view = gv.view == View::Arena ? View::Solo : View::Arena;
        haptic(Buzz::Press);
        showGame();
      }
      break;
    case Gest::Long:
      haptic(Buzz::Long);
      showMenu();
      break;
    default: break;
  }
}

// The turn moved (passed here, on another dial, or rolled): select that player if this dial controls them.
// Players can still tap other seats afterwards; that doesn't pass the turn.
void gameFollowTurn(uint32_t now) {
  static uint8_t lastTurn = NOBODY;
  static uint16_t lastTurnNum = 0;
  if (G->s.turn == lastTurn && G->s.turnNum == lastTurnNum) return;
  if (cur != Scr::Game || ringOpen() || damageOpen() || roll.on) return;   // wait until the overlay closes
  lastTurn = G->s.turn; lastTurnNum = G->s.turnNum;
  if (turnsOn() && G->s.turn != G->s.sel) {
    selectPlayer(G->s.turn);
    if (G->s.sel == G->s.turn) refreshGame(now);
  }
}

void gameTick(uint32_t now) {
  static uint32_t lastRefresh = 0;
  if (cur == Scr::Game && damageTick(now)) refreshGame(now);
  if (cur == Scr::Game && ringOpen() && now - gv.fieldTouchedMs > 8000) {   // the ring closes itself when idle
    closeRing();
    refreshGame(now);
  }
  if (pendingRoll && cur == Scr::Game && gv.view == View::Arena && !ringOpen() && !damageOpen() && !roll.on &&
      link_table_ready()) {   // every dial has named its players: roll for who goes first
    pendingRoll = false;
    startRoll();
    refreshGame(now);
  }
  if (hubTapMs && now - hubTapMs >= 350) {   // single tap on the hub (no second tap): pass the turn
    hubTapMs = 0;
    if (cur == Scr::Game && !ringOpen() && !damageOpen() && turnsOn()) { passTurn(now); refreshGame(now); }
  }
  // Cheap periodic refresh: clears pending-delta badges once the merge window passes.
  if (cur == Scr::Game && now - lastRefresh >= 100) {
    lastRefresh = now;
    refreshGame(now);
  }
}

void gameSync(uint8_t ev, uint32_t now) {
  if (ev & LINK_STRUCTURAL) {
    if (cur == Scr::Joining || (cur == Scr::Wait && waitingThenSeats())) { haptic(Buzz::Long); showSeats(true); }
    else if (cur == Scr::Game || cur == Scr::Setup || cur == Scr::Wait) {
      // The host started a new game: this dial names its own players (then the game).
      if (link_mode() == LINK_JOIN && S->seatMask) showNamesForJoin(); else showGame();
    }
    if ((ev & LINK_ROLL) && cur == Scr::Game && gv.view == View::Arena) spinTo(link_roll_winner());
    return;
  }
  if (ev & LINK_ROLL) {   // someone rolled for first player: spin here too (or just take the result elsewhere)
    if (cur == Scr::Game && gv.view == View::Arena && !ringOpen() && !damageOpen() && !roll.on) spinTo(link_roll_winner());
    else if (!roll.on && link_mode() == LINK_HOST) { roll.winner = link_roll_winner(); rollSettle(now); }
  }
  if ((ev & LINK_CHANGED) && cur == Scr::Game) refreshGame(now);
  if ((ev & LINK_CHANGED) && cur == Scr::Names && namingForJoin()) namesRefresh();   // names taken elsewhere
}
