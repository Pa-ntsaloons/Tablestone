// Tablestone UI: knob-first. Rotate = change value, tap = select / cycle, swipe = switch player / view,
// long-press = menu. Everything runs on one thread (Arduino loop), no locking needed.
#include "ui.h"
#include <Arduino.h>
#include <lvgl.h>
#include <math.h>
#include <string.h>
#include <ctype.h>
#include "esp_heap_caps.h"
#include "hw/display.h"
#include "hw/haptic.h"
#include "hw/power.h"
#include "net/link.h"
#include "board.h"

LV_FONT_DECLARE(font_num120);
LV_FONT_DECLARE(font_num76);
LV_FONT_DECLARE(font_num40);
LV_FONT_DECLARE(font_num58);

bool g_settingsDirty = false;

static Game* G;
static Settings* S;

// ---------------------------------------------------------------- palette / helpers
static const uint32_t PCOL[MAXP] = {0xE5484D, 0x3E8BFF, 0x30C37A, 0xF5A524, 0xA970FF, 0x12B5C9};
static lv_color_t pcol(int i) { return lv_color_hex(PCOL[i % MAXP]); }
static lv_color_t pdim(int i) { return lv_color_mix(pcol(i), lv_color_black(), 96); }
static const lv_color_t C_TXT = lv_color_hex(0xFFFFFF);
static const lv_color_t C_MUTED = lv_color_hex(0x8A8A8A);
static const lv_color_t C_FAINT = lv_color_hex(0x444444);
static const lv_color_t C_UP = lv_color_hex(0x4ADE80);
static const lv_color_t C_DOWN = lv_color_hex(0xFF6B6B);
static const lv_color_t C_OUT = lv_color_hex(0x2A2A2A);
static const lv_color_t C_ACCENT = lv_color_hex(0xF5A524);

static lv_obj_t* root = nullptr;

static lv_obj_t* box(lv_obj_t* par) {
  lv_obj_t* o = lv_obj_create(par);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_pad_all(o, 0, 0);
  lv_obj_set_style_border_width(o, 0, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
  return o;
}

static lv_obj_t* label(lv_obj_t* par, const lv_font_t* f, lv_color_t c, int x, int y, const char* t = "") {
  lv_obj_t* l = lv_label_create(par);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(l, t);
  lv_obj_align(l, LV_ALIGN_CENTER, x, y);
  return l;
}

// Only touch LVGL when text actually changes (avoids needless redraws).
static void setText(lv_obj_t* l, const char* t) {
  if (strcmp(lv_label_get_text(l), t) != 0) lv_label_set_text(l, t);
}
static void setColor(lv_obj_t* l, lv_color_t c) {
  if (lv_obj_get_style_text_color(l, 0).full != c.full) lv_obj_set_style_text_color(l, c, 0);
}
static void setFont(lv_obj_t* l, const lv_font_t* f) {
  if (lv_obj_get_style_text_font(l, 0) != f) lv_obj_set_style_text_font(l, f, 0);
}

static lv_obj_t* arc(lv_obj_t* par, int size, int width, lv_color_t c, int a0, int a1) {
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

static void newRoot() {
  if (root) lv_obj_del(root);
  root = box(lv_scr_act());
  lv_obj_set_size(root, LCD_W, LCD_H);
  lv_obj_center(root);
}

static const lv_font_t* numFont(int v, bool big) {
  int len = (v < 0) + (abs(v) >= 1000 ? 4 : abs(v) >= 100 ? 3 : abs(v) >= 10 ? 2 : 1) + (abs(v) >= 10000);
  if (big) return len <= 3 ? &font_num120 : &font_num76;
  return len <= 3 ? &font_num76 : &font_num40;
}

// Battery: a symbol + percent for small corners of the UI ("" when on USB power).
static void battText(char* out, int n) {
  if (power_external()) { snprintf(out, n, LV_SYMBOL_CHARGE); return; }
  int p = power_pct();
  const char* sym = p > 80 ? LV_SYMBOL_BATTERY_FULL : p > 55 ? LV_SYMBOL_BATTERY_3 : p > 30 ? LV_SYMBOL_BATTERY_2
                  : p > 10 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
  snprintf(out, n, "%s %d%%", sym, p);
}

// ---------------------------------------------------------------- wheel list (menu / setup / history)
constexpr int WSLOTS = 5;
typedef void (*ItemFn)(int idx, char* out, int n);
// Optional picture beside a row (e.g. a game's logo) and its colour.
typedef const lv_img_dsc_t* (*IconFn)(int i, uint32_t* tint);
struct Wheel {
  lv_obj_t* lbl[WSLOTS];
  lv_obj_t* ico[WSLOTS] = {};
  IconFn icon = nullptr;
  lv_obj_t* pill;
  int idx = 0, count = 0;
  ItemFn item = nullptr;
};

static void wheelBuild(Wheel& w, lv_obj_t* par, int count, ItemFn fn, int idx = 0) {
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
static void wheelSetIcons(Wheel& w, lv_obj_t* par, IconFn fn) {
  w.icon = fn;
  for (int k = 1; k <= 3; k++) {
    w.ico[k] = lv_img_create(par);
    lv_obj_align(w.ico[k], LV_ALIGN_CENTER, k == 2 ? -112 : -100, k == 2 ? 0 : (k == 1 ? -60 : 60));
    lv_obj_set_style_img_recolor_opa(w.ico[k], LV_OPA_COVER, 0);
    lv_obj_align(w.lbl[k], LV_ALIGN_CENTER, 22, k == 2 ? 0 : (k == 1 ? -60 : 60));
    lv_obj_set_width(w.lbl[k], k == 2 ? 226 : 200);
  }
}

static void wheelDraw(Wheel& w) {
  char buf[48];
  for (int k = 0; k < WSLOTS; k++) {
    int i = w.idx + k - 2;
    if (i >= 0 && i < w.count) w.item(i, buf, sizeof buf);
    else buf[0] = 0;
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

static void wheelSetEditing(Wheel& w, bool on) {
  lv_obj_set_style_border_color(w.pill, on ? C_ACCENT : lv_color_hex(0x3A3A3A), 0);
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

// Returns true if it moved.
static bool wheelMove(Wheel& w, int d) {
  int n = w.idx + d;
  if (n < 0) n = 0;
  if (n >= w.count) n = w.count - 1;
  if (n == w.idx) { haptic(Buzz::Edge); return false; }
  w.idx = n;
  haptic(Buzz::Tick);
  wheelDraw(w);
  return true;
}

// ---------------------------------------------------------------- screens
enum class Scr : uint8_t { Start, Multi, Joining, Setup, Game, Menu, History, Names, Keys, Seats };
static Scr cur = Scr::Setup;
static uint32_t lastDetentMs = 0;

static void showSetup(int page);
static void showGame();
static void showMenu(bool settingsOnly = false);
static void menuTap(uint32_t now, int forceId = -1);
static void playAgainPrompt(uint32_t now);
static void showHistory();
static void showNames(uint8_t player);
enum KbMode : uint8_t { KB_PLAYER, KB_DIAL, KB_HOSTPIN, KB_JOINPIN, KB_ROSTER };
static void showKeys(uint8_t mode, bool fromSettings = false);
static void cpyStr(char* d, const char* s, int n) { strncpy(d, s, n - 1); d[n - 1] = 0; }
static void showSeats(bool thenGame = false);
static void showStart();
static void showJoining();

static Roster roster;
static struct {
  Wheel wheel;
  uint8_t player;
  bool manage;        // opened from Settings: add / rename / delete saved names
  int edit = -1;      // manage: name whose actions are showing (-1 = the list)
  int kbEdit = -1;    // keyboard: name being renamed (-1 = a new one)
  bool delConfirm;
} nm;
static void showRoster(int focus = -1);

// ---------------------------------------------------------------- setup (quick start)
static struct {
  int page = 0;
  uint8_t preset = PS_CMDR, players = 4;
  bool track = false, timer = true;   // turns page check boxes (timer is greyed out while track is off)
  bool pendingRoll = false;   // roll for first player once the game screen is up
  int16_t start = 40;
  Wheel wheel;
  lv_obj_t* big = nullptr;
} su;

static void presetItem(int i, char* out, int n) { snprintf(out, n, "%s", PRESETS[i].name); }

LV_IMG_DECLARE(logo_magic);
LV_IMG_DECLARE(logo_lorcana);
static const lv_img_dsc_t* presetIcon(int i, uint32_t* tint) {
  switch (i) {
    case PS_MTG20: case PS_CMDR: *tint = 0xF06A1E; return &logo_magic;
    case PS_LORCANA: *tint = 0xE8C878; return &logo_lorcana;
    default: return nullptr;
  }
}

// Turns page: two check boxes and a Start button.
constexpr int SU_TRACKY = -54, SU_TIMERY = 2, SU_STARTY = 78;
static void checkRow(int y, bool on, bool enabled, const char* text) {
  lv_color_t fg = enabled ? C_TXT : C_FAINT;
  lv_obj_t* b = box(root);
  lv_obj_set_size(b, 34, 34);
  lv_obj_set_style_radius(b, 8, 0);
  lv_obj_set_style_border_width(b, 3, 0);
  lv_obj_set_style_border_color(b, enabled ? (on ? C_ACCENT : C_MUTED) : C_FAINT, 0);
  if (on) {
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, enabled ? C_ACCENT : C_FAINT, 0);
  }
  lv_obj_align(b, LV_ALIGN_CENTER, -100, y);
  if (on) label(b, &lv_font_montserrat_20, lv_color_hex(0x000000), 0, 0, LV_SYMBOL_OK);
  lv_obj_t* l = label(root, &lv_font_montserrat_20, fg, 0, y, text);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, LCD_W / 2 - 70, y);
}
static void setupTurnsDraw() {
  bool can = su.players > 1;
  checkRow(SU_TRACKY, su.track && can, can, "Track turns");
  checkRow(SU_TIMERY, su.timer && su.track && can, su.track && can, "Turn timer");
  lv_obj_t* go = box(root);
  lv_obj_set_size(go, 170, 50);
  lv_obj_set_style_radius(go, 25, 0);
  lv_obj_set_style_bg_opa(go, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(go, C_ACCENT, 0);
  lv_obj_align(go, LV_ALIGN_CENTER, 0, SU_STARTY);
  label(go, &lv_font_montserrat_20, lv_color_hex(0x000000), 0, 0, "START");
  if (!can) label(root, &lv_font_montserrat_14, C_MUTED, 0, 118, "turns need 2+ players");
}
// Tap on the turns page: toggle a box, or Start the game.
static void setupConfirm();
static void setupTurnsTap(int x, int y) {
  int dy = y - LCD_H / 2;
  bool can = su.players > 1;
  (void)x;
  if (dy > SU_STARTY - 32 && dy < SU_STARTY + 32) { setupConfirm(); return; }
  if (can && dy > SU_TRACKY - 26 && dy < SU_TRACKY + 26) { su.track = !su.track; haptic(Buzz::Press); showSetup(3); return; }
  if (dy > SU_TIMERY - 26 && dy < SU_TIMERY + 26) {
    if (!(can && su.track)) { haptic(Buzz::Edge); return; }
    su.timer = !su.timer; haptic(Buzz::Press); showSetup(3); return;
  }
}

static void pageDots(int page) {
  for (int i = 0; i < 4; i++) {
    lv_obj_t* d = box(root);
    lv_obj_set_size(d, 10, 10);
    lv_obj_set_style_radius(d, 5, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(d, i == page ? C_TXT : C_FAINT, 0);
    lv_obj_align(d, LV_ALIGN_CENTER, i * 22 - 33, 150);
  }
}

static void setupBigRefresh() {
  char b[16];
  int v = su.page == 1 ? su.players : su.start;
  snprintf(b, sizeof b, "%d", v);
  setFont(su.big, numFont(v, true));
  setText(su.big, b);
}

static void showSetup(int page) {
  cur = Scr::Setup;
  su.page = page;
  newRoot();
  static const char* titles[4] = {"CHOOSE GAME", "PLAYERS", "STARTING", "TURNS"};
  char t[32];
  if (page == 2) snprintf(t, sizeof t, "STARTING %s", PRESETS[su.preset].mainLabel);
  else snprintf(t, sizeof t, "%s", titles[page]);
  label(root, &lv_font_montserrat_20, C_ACCENT, 0, -148, t);
  if (page == 0) {
    wheelBuild(su.wheel, root, PS_COUNT, presetItem, su.preset);
    wheelSetIcons(su.wheel, root, presetIcon);
    wheelDraw(su.wheel);
  } else if (page == 3) {
    setupTurnsDraw();
  } else {
    su.big = label(root, &font_num120, C_TXT, 0, -4, "");
    label(root, &lv_font_montserrat_14, C_MUTED, 0, 92, "turn to set  -  tap for next");
    setupBigRefresh();
  }
  pageDots(page);
}

static void setupKnob(int d, uint32_t now) {
  if (su.page == 3) { haptic(Buzz::Edge); return; }
  if (su.page == 0) {
    if (wheelMove(su.wheel, d)) {
      su.preset = su.wheel.idx;
      su.start = PRESETS[su.preset].start;
    }
    return;
  }
  if (su.page == 1) {
    int n = su.players + d;
    if (n < 1 || n > MAXP) { haptic(Buzz::Edge); return; }
    su.players = n;
  } else {
    const PresetDef& P = PRESETS[su.preset];
    int step = (now - lastDetentMs < 45) ? P.fastStep : P.step;
    if (step < 1) step = 1;
    int v = su.start + d * step;
    if (v < 1 && !(P.flags & PF_COUNTUP)) v = 1;
    if (v < 0) v = 0;
    if (v > 30000) v = 30000;
    if (v == su.start) { haptic(Buzz::Edge); return; }
    su.start = v;
  }
  haptic(Buzz::Tick);
  setupBigRefresh();
}

static void setupConfirm() {
  haptic(Buzz::Press);
  if (su.page < 3) { showSetup(su.page + 1); return; }
  G->newGame(su.preset, su.players, su.start);
  bool track = su.track && su.players > 1;
  G->s.timerCfg = su.timer ? 0 : 0x80;
  su.pendingRoll = track;
  link_new_game();
  S->lastPreset = su.preset; S->lastPlayers = su.players; S->lastStart = su.start;
  g_settingsDirty = true;
  if (link_mode() == LINK_HOST) showSeats(true);   // host: pick this dial's players first
  else showGame();
}

// ---------------------------------------------------------------- game screen
enum class View : uint8_t { Arena, Solo };
static struct {
  View view = View::Arena;
  uint8_t field = F_LIFE;
  uint32_t fieldTouchedMs = 0;
  // arena
  lv_obj_t* wedge[MAXP];
  lv_obj_t* seat[MAXP];            // canvas (an lv_img) so it can be rotated to face its seat
  lv_color_t* seatBuf[MAXP];
  char seatKey[MAXP][64];
  int seatW, seatH;
  lv_obj_t* hub;
  lv_obj_t* hubC;              // hub text, drawn on a canvas so it can turn toward the selected player
  char hubKey[64];
  int hubAngle;                // tenths of a degree, as lv_img uses
  lv_obj_t* ptr;               // little arrow on the hub's rim pointing at the selected player
  int ptrAngle;
  // solo
  lv_obj_t* ring; lv_obj_t* prog;
  lv_obj_t* name; lv_obj_t* num; lv_obj_t* delta; lv_obj_t* tgt; lv_obj_t* aux; lv_obj_t* info;
  lv_obj_t* dot[MAXP];
} gs;

// Counter ring overlay: tap a player -> buttons around the edge, tap one, turn the knob.
constexpr uint8_t RG_DONE = 0xFE;
constexpr uint8_t RG_NAME = 0xFD;
static struct {
  lv_obj_t* ov = nullptr;
  uint8_t item[20];
  lv_obj_t* btn[20];
  lv_obj_t* btnLbl[20];
  int n = 0;
  lv_obj_t *title, *val, *sub;   // unused when drawn on the centre canvas
  int rot;                       // degrees: the ring turns to face the player it belongs to
  lv_obj_t* ctr;                 // centre text canvas
  char ctrKey[64];
  lv_color_t lblBg[20];
  char lblKey[20][16];
} rg;
constexpr int RG_LW = 50, RG_LH = 16, RG_CW = 200, RG_CH = 140;

// Players this dial controls (all of them on a shared dial).
static bool mine(int i) { return !S->seatMask || ((S->seatMask >> i) & 1); }
static int firstMine() {
  if (!S->seatMask) return -1;
  for (int i = 0; i < G->s.nPlayers; i++) if ((S->seatMask >> i) & 1) return i;
  return -1;
}
static void displayName(int i, char* out, int n) {
  if (G->s.p[i].name[0]) snprintf(out, n, "%s", G->s.p[i].name);
  else snprintf(out, n, "PLAYER %d", i + 1);
}
static lv_color_t pfaint(int i) { return lv_color_mix(pcol(i), lv_color_black(), 40); }
// LVGL degrees (0 = 3 o'clock, clockwise). Seats go evenly around; this dial's own seat sits at the bottom.
static float seatAngle(int i, int n) {
  int off = firstMine() < 0 ? 0 : firstMine();
  return 90.0f + ((i - off + n) % n) * 360.0f / n;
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

// ---- drag arrow (attacker -> target) drawn live while the finger moves in the all-players view
static lv_obj_t* arrowBg = nullptr;
static lv_obj_t* arrowFg = nullptr;
static lv_point_t arrowPts[5];
static int8_t arrowFrom = -1, arrowTgt = -1;   // arrowTgt: seat, -1 none, ALL_TGT = every opponent
constexpr int8_t ALL_TGT = -2;
constexpr uint8_t TGT_ALL = 0xFF;             // damage panel target = all opponents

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

static void arrowHide() {
  if (!arrowFg || lv_obj_has_flag(arrowFg, LV_OBJ_FLAG_HIDDEN)) return;
  lv_obj_add_flag(arrowFg, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(arrowBg, LV_OBJ_FLAG_HIDDEN);
  arrowFrom = arrowTgt = -1;
}

constexpr int HUB_W = 92, HUB_H = 88;
static const lv_color_t HUB_BG = LV_COLOR_MAKE(0x0C, 0x0C, 0x0C);

// The hub and its arrow follow whose turn it is (shared by every linked dial); without turns, the selection.
static bool turnsOn() { return G->s.turn != NOBODY && G->s.turn < G->s.nPlayers; }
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
static uint8_t focusP() { return turnsOn() ? G->s.turn : G->s.sel; }
static struct { bool on; uint8_t winner; uint32_t lastTickSeat; } roll;

// With "Face seats" on, the hub turns so its text reads upright for that player.
static int hubTargetAngle() {
  if (!S->faceText || G->s.nPlayers < 2) return 0;
  int a = (int)lroundf(seatAngle(focusP(), G->s.nPlayers) - 90.0f);
  return ((a % 360 + 360) % 360) * 10;
}

static int ptrTargetAngle() {
  if (G->s.nPlayers < 2) return 0;
  int a = (int)lroundf(seatAngle(focusP(), G->s.nPlayers) - 90.0f);
  return ((a % 360 + 360) % 360) * 10;
}

// Arrow: a small triangle drawn fresh on a tiny canvas that travels round the inside of the hub's rim.
constexpr int PTR_R = 53, PTR_S = 18;
static lv_color_t ptrCol;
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
  d.bg_color = ptrCol;
  d.bg_opa = LV_OPA_COVER;
  lv_canvas_draw_polygon(gs.ptr, pts, 3, &d);
}

static void hubAnimCb(void* obj, int32_t v) {
  int a = ((v % 3600) + 3600) % 3600;
  if (obj == gs.ptr) {
    gs.ptrAngle = a; placePtr(a);
    if (roll.on) {   // click as the spinning arrow passes each seat
      int n = G->s.nPlayers;
      float deg = a / 10.0f + 90.0f;
      int seat = 0; float best = 999;
      for (int i = 0; i < n; i++) {
        float d = fabsf(fmodf(deg - seatAngle(i, n) + 540.0f, 360.0f) - 180.0f);
        if (d < best) { best = d; seat = i; }
      }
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

static void refreshGame(uint32_t now);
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
  int a = (int)lroundf(seatAngle(roll.winner, G->s.nPlayers) - 90.0f);
  int target = ((a % 360 + 360) % 360) * 10;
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
static void startRoll() {
  if (!gs.ptr || G->s.nPlayers < 2 || roll.on) return;
  uint8_t alive[MAXP]; int na = 0;
  for (int i = 0; i < G->s.nPlayers; i++) if (!G->isOut(i)) alive[na++] = i;
  if (!na) return;
  uint8_t w = alive[esp_random() % na];
  if (link_roll(w)) spinTo(w);
}

// Pass the turn to the next player still in (any dial may do it; the host keeps everyone in step).
static void passTurn(uint32_t now) {
  if (!turnsOn()) return;
  uint8_t prev = G->s.turn;
  G->passTurn(now);
  link_local_turn(prev, 2, now);
  haptic(Buzz::Long);
}

static void drawHub(const char* top, lv_color_t topC, const char* mid, lv_color_t midC, const char* bot) {
  char key[64];
  snprintf(key, sizeof key, "%s|%04x|%s|%04x|%s", top, topC.full, mid, midC.full, bot);
  if (!strcmp(key, gs.hubKey)) return;
  strcpy(gs.hubKey, key);
  lv_obj_t* c = gs.hubC;
  lv_canvas_fill_bg(c, HUB_BG, LV_OPA_COVER);
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.align = LV_TEXT_ALIGN_CENTER;
  d.font = &lv_font_montserrat_14; d.color = topC;
  lv_canvas_draw_text(c, 0, 0, HUB_W, &d, top);
  d.font = &lv_font_montserrat_28; d.color = midC;
  lv_canvas_draw_text(c, 0, 17, HUB_W, &d, mid);
  d.font = &lv_font_montserrat_14; d.color = C_MUTED;
  if (bot[0]) lv_canvas_draw_text(c, 0, 51, HUB_W, &d, bot);
  lv_canvas_draw_text(c, 0, 70, HUB_W, &d, LV_SYMBOL_LIST);   // menu affordance: tap the hub
}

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
    if (!gs.seatBuf[i])
      gs.seatBuf[i] = (lv_color_t*)heap_caps_malloc(LV_CANVAS_BUF_SIZE_TRUE_COLOR(136, 92), MALLOC_CAP_SPIRAM);
    lv_obj_t* c = lv_canvas_create(root);
    lv_canvas_set_buffer(c, gs.seatBuf[i], gs.seatW, gs.seatH, LV_IMG_CF_TRUE_COLOR);
    lv_obj_align(c, LV_ALIGN_CENTER, cx, cy);
    lv_img_set_pivot(c, gs.seatW / 2, gs.seatH / 2);
    lv_img_set_antialias(c, true);
    if (S->faceText) lv_img_set_angle(c, (((int)lroundf(th - 90.0f) + 360) % 360) * 10);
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
  if (!hubBuf) hubBuf = (lv_color_t*)heap_caps_malloc(LV_CANVAS_BUF_SIZE_TRUE_COLOR(HUB_W, HUB_H), MALLOC_CAP_SPIRAM);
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
  ptrCol = pcol(G->s.sel);
  gs.ptr = G->s.nPlayers > 1 ? gs.ptr : (lv_obj_add_flag(gs.ptr, LV_OBJ_FLAG_HIDDEN), gs.ptr);
  gs.ptrAngle = ptrTargetAngle();
  placePtr(gs.ptrAngle);
  arrowBg = mkArrowLine(16, lv_color_black());   // dark outline so the arrow reads on any colour
  arrowFg = mkArrowLine(8, C_TXT);
}

// Draw one seat's number into its canvas; skipped when nothing changed.
static void drawSeat(int i, lv_color_t bg, lv_color_t fg, const lv_font_t* f, const char* name, const char* num,
                     const char* sub) {
  char key[64];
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
  lv_canvas_draw_text(c, 0, 0, gs.seatW, &d, name);
  if (sub[0]) lv_canvas_draw_text(c, 0, gs.seatH - 17, gs.seatW, &d, sub);
}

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

static void fmtDelta(char* b, int n, int d) { snprintf(b, n, d > 0 ? "+%d" : "%d", d); }

static int pendingDelta(uint8_t pl, uint8_t field, uint32_t now) {
  const Event* e = G->lastEvent();
  if (!e || !G->lastIsFresh(now) || e->player != pl || e->field != field) return 0;
  return e->delta;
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
    char nmb[NAME_LEN + 8];
    displayName(i, nmb, sizeof nmb);
    drawSeat(i, wc, out ? C_FAINT : (mine(i) ? C_TXT : lv_color_hex(0xB0B0B0)), n >= 5 ? &font_num40 : numFont(v, false),
             nmb, b, sub);
  }
  uint8_t fp = focusP();
  char top[NAME_LEN + 8], mid[16];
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
  if (link_mode() == LINK_JOIN && !link_connected())
    snprintf(b, sizeof b, "%s", link_join_state() == JS_REJECTED ? "WRONG PIN" : link_join_state() == JS_SCANNING ? "NOT JOINED" : "NO HOST");
  else if (win != NOBODY) snprintf(b, sizeof b, "%s", link_mode() == LINK_JOIN ? "GAME OVER" : "TAP: PLAY AGAIN");
  else if (!power_external() && power_pct() <= 10) battText(b, sizeof b);
  else if (turnView && G->s.dayNight) snprintf(b, sizeof b, "R%u  %s", G->s.turnNum, G->s.dayNight == 1 ? "DAY" : "NIGHT");
  else if (turnView) snprintf(b, sizeof b, "ROUND %u", G->s.turnNum);
  else if (G->s.dayNight) snprintf(b, sizeof b, "%s", G->s.dayNight == 1 ? "DAY" : "NIGHT");
  else battText(b, sizeof b);
  drawHub(top, pcol(fp), mid, midC, b);
  lv_color_t pc = roll.on ? C_TXT : pcol(focusP());
  if (ptrCol.full != pc.full) { ptrCol = pc; placePtr(gs.ptrAngle); }
  hubTurn();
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
  if (link_mode() == LINK_JOIN && !link_connected())
    snprintf(b, sizeof b, "%s", link_join_state() == JS_REJECTED ? "WRONG PIN" : link_join_state() == JS_SCANNING ? "NOT JOINED" : "NO HOST");
  else if (G->s.dayNight) snprintf(b, sizeof b, "%s", G->s.dayNight == 1 ? "DAY" : "NIGHT");
  else battText(b, sizeof b);
  setText(gs.info, b);
  for (int i = 0; i < n; i++) {
    lv_color_t dc = i == sel ? C_TXT : (G->isOut(i) ? C_OUT : pdim(i));
    if (lv_obj_get_style_bg_color(gs.dot[i], 0).full != dc.full) lv_obj_set_style_bg_color(gs.dot[i], dc, 0);
  }
}

// ---- counter ring
LV_IMG_DECLARE(ico_crown);
LV_IMG_DECLARE(ico_infect);   // the poison symbol
LV_IMG_DECLARE(ico_energy);
LV_IMG_DECLARE(ico_exp);
LV_IMG_DECLARE(ico_rad);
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
static int rgBtnR = 27, rgLw = 50;   // inner radius of a ring button; width of its word canvas
static void canvasRoundBg(lv_obj_t* c, int w, int h, lv_color_t bg) {
  lv_canvas_fill_bg(c, lv_color_black(), LV_OPA_COVER);
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = bg; d.bg_opa = LV_OPA_COVER; d.radius = LV_RADIUS_CIRCLE;
  lv_canvas_draw_rect(c, w / 2 - rgBtnR, h / 2 - rgBtnR, rgBtnR * 2, rgBtnR * 2, &d);
}

// Button words and the centre are drawn on small canvases so they can be turned toward the player.
static void ringLblDraw(int k, const char* t) {
  if (!strcmp(rg.lblKey[k], t)) return;
  strncpy(rg.lblKey[k], t, sizeof rg.lblKey[k] - 1);
  rg.lblKey[k][sizeof rg.lblKey[k] - 1] = 0;
  canvasRoundBg(rg.btnLbl[k], rgLw, RG_LH, rg.lblBg[k]);
  if (!t[0]) return;
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.font = &lv_font_montserrat_14; d.color = C_TXT; d.align = LV_TEXT_ALIGN_CENTER;
  lv_canvas_draw_text(rg.btnLbl[k], 0, 0, rgLw, &d, t);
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
  else if (it >= F_CMD0 && it < F_CMD0 + MAXP * 2) snprintf(out, n, (gs.field == it + 1) ? "CMD B" : "CMD");
  else if (it >= F_CTR0 && it < F_CTR0 + NCTR) snprintf(out, n, "%s", P.ctr[it - F_CTR0]);
  else if (it == F_MONARCH) snprintf(out, n, "%s", "");   // crown icon
  else if (it == RG_NAME) snprintf(out, n, "NAME");
  else snprintf(out, n, "OK");
}

static void refreshRing(uint32_t now) {
  // (icons replace the word on symbol counters)
  int sel = G->s.sel;
  char b[40];
  for (int k = 0; k < rg.n; k++) {
    uint8_t it = rg.item[k];
    bool active = it == gs.field || (it >= F_CMD0 && it < F_CMD0 + MAXP * 2 && gs.field == it + 1) ||
                  (it == F_MONARCH && G->s.monarch == sel);
    lv_color_t bc = active ? C_TXT : lv_color_hex(0x000000);
    if (lv_obj_get_style_border_color(rg.btn[k], 0).full != bc.full) lv_obj_set_style_border_color(rg.btn[k], bc, 0);
    ringLabel(it, b, sizeof b);
    if (ringIcon(it)) b[0] = 0;
    ringLblDraw(k, b);
  }
  char f[24], vb[16], sb[40];
  G->fieldName(gs.field, f, sizeof f);
  int v = G->get(sel, gs.field);
  snprintf(vb, sizeof vb, "%d", v);
  int pd = pendingDelta(sel, gs.field, now);
  lv_color_t sc = C_MUTED;
  if (pd) { fmtDelta(sb, sizeof sb, pd); sc = pd > 0 ? C_UP : C_DOWN; }
  else snprintf(sb, sizeof sb, "P%d  %s %d", sel + 1, G->preset().mainLabel, G->s.p[sel].life);
  ringCtrDraw(f, pcol(sel), vb, v, sb, sc);
}

static void closeRing() {
  if (!rg.ov) return;
  lv_obj_del(rg.ov);
  rg.ov = nullptr;
  gs.field = F_LIFE;
  G->seal();
}

static void openRing(uint32_t now) {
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

  rg.ov = box(root);
  lv_obj_set_size(rg.ov, LCD_W, LCD_H);
  lv_obj_center(rg.ov);
  lv_obj_set_style_bg_color(rg.ov, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(rg.ov, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(rg.ov, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(rg.ov, 6, 0);
  lv_obj_set_style_border_color(rg.ov, pcol(sel), 0);
  // Arena: face the player's seat. Single-player view is upright, so the ring is too.
  rg.rot = (S->faceText && G->s.nPlayers > 1 && gs.view == View::Arena) ? ((int)lroundf(seatAngle(sel, G->s.nPlayers) - 90.0f) % 360 + 360) % 360 : 0;
  static lv_color_t* ctrBuf = nullptr;
  static lv_color_t* lblBuf = nullptr;
  if (!ctrBuf) ctrBuf = (lv_color_t*)heap_caps_malloc(LV_CANVAS_BUF_SIZE_TRUE_COLOR(RG_CW, RG_CH), MALLOC_CAP_SPIRAM);
  if (!lblBuf) lblBuf = (lv_color_t*)heap_caps_malloc(20 * LV_CANVAS_BUF_SIZE_TRUE_COLOR(RG_LW, RG_LH), MALLOC_CAP_SPIRAM);
  rg.ctr = lv_canvas_create(rg.ov);          // first, so the buttons draw over its corners
  lv_canvas_set_buffer(rg.ctr, ctrBuf, RG_CW, RG_CH, LV_IMG_CF_TRUE_COLOR);
  lv_obj_center(rg.ctr);
  lv_img_set_pivot(rg.ctr, RG_CW / 2, RG_CH / 2);
  lv_img_set_antialias(rg.ctr, rg.rot % 90 != 0);
  lv_img_set_angle(rg.ctr, rg.rot * 10);
  rg.ctrKey[0] = 0;
  int bs = rg.n > 11 ? 52 : 60;
  rgBtnR = bs / 2 - 3;   // inside the 3 px border
  rgLw = rgBtnR * 2 - 2 < RG_LW ? rgBtnR * 2 - 2 : RG_LW;
  for (int k = 0; k < rg.n; k++) {
    uint8_t it = rg.item[k];
    float a = ringAngle(k) * DEG_TO_RAD;
    lv_obj_t* b = box(rg.ov);
    lv_obj_set_size(b, bs, bs);
    lv_obj_align(b, LV_ALIGN_CENTER, (int)lroundf(142 * cosf(a)), (int)lroundf(142 * sinf(a)));
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_color_t bg = lv_color_hex(0x2A2A2A);
    if (it >= F_CMD0 && it < F_CMD0 + MAXP * 2) bg = pcol((it - F_CMD0) / 2);
    else if (it == RG_DONE) bg = lv_color_hex(0x1F5130);
    else if (it == F_MONARCH) bg = lv_color_hex(0x6B5310);
    else if (it == RG_NAME) bg = lv_color_hex(0x23395E);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_border_width(b, 3, 0);
    lv_obj_set_style_border_color(b, lv_color_black(), 0);
    rg.btn[k] = b;
    const lv_img_dsc_t* ic = ringIcon(it);
    bool exact = rg.rot % 90 == 0;   // quarter turns need no smoothing (and smoothing leaves dark edges)
    if (ic) {   // symbols are painted onto a canvas: LVGL can't turn an alpha-only image
      static lv_color_t* icoBuf = nullptr;
      if (!icoBuf) icoBuf = (lv_color_t*)heap_caps_malloc(20 * LV_CANVAS_BUF_SIZE_TRUE_COLOR(40, 40), MALLOC_CAP_SPIRAM);
      lv_obj_t* im = lv_canvas_create(b);
      lv_canvas_set_buffer(im, icoBuf + k * 40 * 40, 40, 40, LV_IMG_CF_TRUE_COLOR);
      canvasRoundBg(im, 40, 40, bg);
      uint32_t tint = it == F_MONARCH ? 0xFFC940 : it == F_POISON ? 0x7CD13A : 0xFFFFFF;
      if (ic == &ico_rad) tint = 0xF2D600;
      lv_draw_img_dsc_t dd;
      lv_draw_img_dsc_init(&dd);
      dd.recolor = lv_color_hex(tint);
      dd.recolor_opa = LV_OPA_COVER;
      lv_canvas_draw_img(im, 0, 0, ic, &dd);
      lv_obj_center(im);
      lv_img_set_pivot(im, 20, 20);
      lv_img_set_antialias(im, !exact);
      lv_img_set_angle(im, rg.rot * 10);
    }
    lv_obj_t* lc = lv_canvas_create(b);
    lv_canvas_set_buffer(lc, lblBuf + k * (LV_CANVAS_BUF_SIZE_TRUE_COLOR(RG_LW, RG_LH) / sizeof(lv_color_t)), rgLw, RG_LH,
                         LV_IMG_CF_TRUE_COLOR);
    lv_obj_center(lc);
    lv_img_set_pivot(lc, rgLw / 2, RG_LH / 2);
    lv_img_set_antialias(lc, !exact);
    lv_img_set_angle(lc, rg.rot * 10);
    rg.lblBg[k] = bg;
    rg.lblKey[k][0] = 1; rg.lblKey[k][1] = 0;   // force the first draw
    if (ic) lv_obj_add_flag(lc, LV_OBJ_FLAG_HIDDEN);
    rg.btnLbl[k] = lc;
  }
  gs.field = F_LIFE;
  gs.fieldTouchedMs = now;
  refreshRing(now);
}

static void ringTap(int16_t x, int16_t y, uint32_t now) {
  float dx = x - LCD_W / 2, dy = y - LCD_H / 2;
  if (sqrtf(dx * dx + dy * dy) < 95) { haptic(Buzz::Press); closeRing(); return; }
  float a = atan2f(dy, dx) * RAD_TO_DEG;
  int best = 0; float bd = 999;
  for (int k = 0; k < rg.n; k++) {
    float d = fabsf(fmodf(a - ringAngle(k) + 540.0f, 360.0f) - 180.0f);
    if (d < bd) { bd = d; best = k; }
  }
  uint8_t it = rg.item[best];
  haptic(Buzz::Press);
  gs.fieldTouchedMs = now;
  G->seal();
  if (it == RG_DONE) { closeRing(); return; }
  if (it == RG_NAME) { closeRing(); showNames(G->s.sel); return; }
  if (it == F_MONARCH) { G->setMonarch(G->s.sel, now); link_local_abs(F_MONARCH, G->s.monarch, now); refreshRing(now); return; }
  if (it >= F_CMD0 && it < F_CMD0 + MAXP * 2 && gs.field == it) gs.field = it + 1;   // second tap: partner
  else gs.field = it;
  refreshRing(now);
}

// ---- drag-to-damage panel: drag from one colour to another in the all-players view.
// Effects combine the way the rules do (Magic): e.g. an infect commander with lifelink and double strike.
LV_IMG_DECLARE(ico_cmd);
LV_IMG_DECLARE(ico_infect);
LV_IMG_DECLARE(ico_toxic);
LV_IMG_DECLARE(ico_lifelink);
LV_IMG_DECLARE(ico_double);
LV_IMG_DECLARE(ico_lose);
LV_IMG_DECLARE(ico_drain);
LV_IMG_DECLARE(ico_damage);

enum : uint8_t { DM_CMD, DM_INFECT, DM_TOXIC, DM_LINK, DM_DOUBLE, DM_LOSS, DM_NITEMS };
enum : uint8_t { LOSS_OFF, LOSS_LOSE, LOSS_DRAIN };
static struct {
  lv_obj_t* ov = nullptr;
  uint8_t att, tgt;
  uint8_t cmd;        // 0 off, 1 commander, 2 second (partner) commander
  bool infect, lifelink, dbl;
  uint8_t toxic;      // toxic / poisonous N: 0..3
  uint8_t loss;       // LOSS_*: life loss instead of damage
  int amt;
  uint8_t item[DM_NITEMS];
  lv_obj_t* btn[DM_NITEMS];
  lv_obj_t* ico[DM_NITEMS];
  lv_obj_t* badge[DM_NITEMS];
  int n;
  lv_obj_t *title, *val, *kind, *sub, *ok, *cancel;
  int tip = -1;       // item index whose name is showing
  uint32_t tipUntil;  // 0 = while the finger is down
  uint32_t touched;
} dm;

static const int DM_R = 140, DM_BTN = 52;
static float dmAngle(int k) { return 90.0f + (k - (dm.n - 1) / 2.0f) * 30.0f; }   // fan along the bottom
static bool dmIsDamage() { return dm.loss == LOSS_OFF; }
static bool dmEnabled(uint8_t it) { return it == DM_LOSS || dmIsDamage(); }   // these only modify damage

static const char* dmName(uint8_t it) {
  switch (it) {
    case DM_CMD: return dm.cmd == 2 ? "Commander damage (2nd commander)" : "Commander damage";
    case DM_INFECT: return "Infect";
    case DM_TOXIC: return "Toxic / Poisonous";
    case DM_LINK: return "Lifelink";
    case DM_DOUBLE: return "Double strike";
    default: return dm.loss == LOSS_DRAIN ? "Drain" : dm.loss == LOSS_LOSE ? "Lose life" : "Lose life / Drain";
  }
}
static const char* dmRule(uint8_t it) {
  switch (it) {
    case DM_CMD: return "21 from one commander loses. Tap again for a partner";
    case DM_INFECT: return "deals poison counters instead of life loss";
    case DM_TOXIC: return "combat damage also gives N poison. Tap: 1, 2, 3, off";
    case DM_LINK: return "attacker gains life equal to damage dealt";
    case DM_DOUBLE: return "deals combat damage twice";
    default: return dm.loss == LOSS_DRAIN ? "target loses life, attacker gains it" : "not damage: no lifelink or commander";
  }
}

// What one hit does to one target, and to the attacker.
struct DmgResult { int life, poison, cmd, gain; };
static DmgResult dmCompute() {
  DmgResult r = {0, 0, 0, 0};
  if (!dmIsDamage()) {
    r.life = -dm.amt;
    if (dm.loss == LOSS_DRAIN) r.gain = dm.amt;
    return r;
  }
  int strikes = dm.dbl ? 2 : 1, dealt = dm.amt * strikes;
  if (dm.infect) r.poison += dealt; else r.life -= dealt;
  if (dm.cmd) r.cmd = dealt;                        // commander damage counts even with infect
  if (dm.toxic && dm.amt > 0) r.poison += dm.toxic * strikes;
  if (dm.lifelink) r.gain = dealt;                  // lifelink works with infect too
  return r;
}

static void dmShowTip(int k, uint32_t until) {
  dm.tip = k;
  dm.tipUntil = until;
}

static void refreshDmg() {
  char b[96], na[NAME_LEN + 8], nt[NAME_LEN + 8];
  displayName(dm.att, na, sizeof na);
  if (dm.tgt == TGT_ALL) snprintf(nt, sizeof nt, "EVERYONE"); else displayName(dm.tgt, nt, sizeof nt);
  snprintf(b, sizeof b, "#%06lX %s#  " LV_SYMBOL_RIGHT "  #%06lX %s#", (unsigned long)PCOL[dm.att], na,
           dm.tgt == TGT_ALL ? 0xFFFFFFUL : (unsigned long)PCOL[dm.tgt], nt);
  setText(dm.title, b);
  snprintf(b, sizeof b, "%d", dm.amt);
  setText(dm.val, b);

  // Which kind of hit this is, in words.
  if (!dmIsDamage()) snprintf(b, sizeof b, dm.loss == LOSS_DRAIN ? "DRAIN" : "LIFE LOSS");
  else {
    int l = snprintf(b, sizeof b, "%s%s%s", dm.dbl ? "DOUBLE STRIKE " : "", dm.cmd ? "COMMANDER " : "",
                     dm.infect ? "INFECT DAMAGE" : "DAMAGE");
    (void)l;
  }
  setText(dm.kind, b);

  if (dm.tip >= 0) {
    uint8_t it = dm.item[dm.tip];
    snprintf(b, sizeof b, "#FFFFFF %s#\n%s", dmName(it), dmRule(it));
    setColor(dm.sub, C_MUTED);
  } else {
    DmgResult r = dmCompute();
    int l = snprintf(b, sizeof b, "%s", dm.tgt == TGT_ALL ? "each: " : "");
    if (r.life) l += snprintf(b + l, sizeof b - l, "%d life  ", r.life);
    if (r.poison) l += snprintf(b + l, sizeof b - l, "+%d poison  ", r.poison);
    if (r.cmd) l += snprintf(b + l, sizeof b - l, "+%d cmd%s", r.cmd, dm.cmd == 2 ? " B" : "");
    if (r.gain) snprintf(b + l, sizeof b - l, "\n#%06lX %s +%d life#", (unsigned long)PCOL[dm.att], na,
                         r.gain * (dm.tgt == TGT_ALL ? 1 : 1));
    setColor(dm.sub, C_ACCENT);
  }
  setText(dm.sub, b);

  for (int k = 0; k < dm.n; k++) {
    uint8_t it = dm.item[k];
    bool on = (it == DM_CMD && dm.cmd) || (it == DM_INFECT && dm.infect) || (it == DM_TOXIC && dm.toxic) ||
              (it == DM_LINK && dm.lifelink) || (it == DM_DOUBLE && dm.dbl) || (it == DM_LOSS && dm.loss);
    bool en = dmEnabled(it);
    lv_color_t bc = on && en ? C_TXT : k == dm.tip ? C_ACCENT : lv_color_hex(0x444444);
    lv_obj_set_style_border_color(dm.btn[k], bc, 0);
    lv_obj_set_style_bg_color(dm.btn[k], on && en ? (it == DM_CMD ? pcol(dm.att) : lv_color_hex(0x7A3FD0)) : lv_color_hex(0x202020), 0);
    lv_obj_set_style_opa(dm.btn[k], en ? LV_OPA_COVER : LV_OPA_30, 0);
    lv_obj_set_style_img_recolor(dm.ico[k], on && en ? C_TXT : lv_color_hex(0xA0A0A0), 0);
    if (it == DM_LOSS) lv_img_set_src(dm.ico[k], dm.loss == LOSS_DRAIN ? &ico_drain : &ico_lose);
    const char* bt = "";
    char nb[4];
    if (it == DM_CMD && dm.cmd == 2) bt = "B";
    if (it == DM_TOXIC && dm.toxic) { snprintf(nb, sizeof nb, "%d", dm.toxic); bt = nb; }
    if (it == DM_DOUBLE && dm.dbl) bt = "x2";
    setText(dm.badge[k], bt);
    if (bt[0]) lv_obj_clear_flag(dm.badge[k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(dm.badge[k], LV_OBJ_FLAG_HIDDEN);
  }
}

static void closeDmg() {
  if (!dm.ov) return;
  lv_obj_del(dm.ov);
  dm.ov = nullptr;
}

static lv_obj_t* dmRoundBtn(lv_obj_t* parent, int x, int y, int sz, lv_color_t bg, const char* sym) {
  lv_obj_t* b = box(parent);
  lv_obj_set_size(b, sz, sz);
  lv_obj_align(b, LV_ALIGN_CENTER, x, y);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(b, bg, 0);
  if (sym) label(b, &lv_font_montserrat_20, C_TXT, 0, 0, sym);
  return b;
}

static void openDamage(uint8_t att, uint8_t tgt, uint32_t now) {
  const PresetDef& P = G->preset();
  dm.att = att; dm.tgt = tgt;
  dm.cmd = 0; dm.infect = dm.lifelink = dm.dbl = false; dm.toxic = 0; dm.loss = LOSS_OFF;
  dm.amt = G->s.step > 1 ? G->s.step * 10 : 1;
  dm.touched = now;
  dm.tip = -1;
  dm.n = 0;
  bool magic = P.flags & PF_POISON;              // Magic-style games get the full keyword set
  if (P.flags & PF_CMD) dm.item[dm.n++] = DM_CMD;
  if (magic) { dm.item[dm.n++] = DM_INFECT; dm.item[dm.n++] = DM_TOXIC; }
  dm.item[dm.n++] = DM_LINK;
  if (magic) dm.item[dm.n++] = DM_DOUBLE;
  dm.item[dm.n++] = DM_LOSS;

  dm.ov = box(root);
  lv_obj_set_size(dm.ov, LCD_W, LCD_H);
  lv_obj_center(dm.ov);
  lv_obj_set_style_bg_color(dm.ov, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(dm.ov, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(dm.ov, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(dm.ov, 8, 0);
  lv_obj_set_style_border_color(dm.ov, tgt == TGT_ALL ? C_TXT : pcol(tgt), 0);
  for (int k = 0; k < dm.n; k++) {
    uint8_t it = dm.item[k];
    float a = dmAngle(k) * DEG_TO_RAD;
    lv_obj_t* b = dmRoundBtn(dm.ov, (int)lroundf(DM_R * cosf(a)), (int)lroundf(DM_R * sinf(a)), DM_BTN,
                             lv_color_hex(0x202020), nullptr);
    lv_obj_set_style_border_width(b, 3, 0);
    const lv_img_dsc_t* src = it == DM_CMD ? &ico_cmd : it == DM_INFECT ? &ico_infect : it == DM_TOXIC ? &ico_toxic
                            : it == DM_LINK ? &ico_lifelink : it == DM_DOUBLE ? &ico_double : &ico_lose;
    lv_obj_t* im = lv_img_create(b);
    lv_img_set_src(im, src);
    lv_obj_set_style_img_recolor_opa(im, LV_OPA_COVER, 0);
    lv_obj_set_style_img_recolor(im, C_TXT, 0);
    lv_obj_center(im);
    lv_obj_t* bd = label(b, &lv_font_montserrat_14, lv_color_black(), 17, -17, "");
    lv_obj_set_style_bg_opa(bd, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bd, lv_color_hex(0xFFC940), 0);
    lv_obj_set_style_radius(bd, 6, 0);
    lv_obj_set_style_pad_hor(bd, 3, 0);
    dm.btn[k] = b; dm.ico[k] = im; dm.badge[k] = bd;
  }
  dm.cancel = dmRoundBtn(dm.ov, -128, -40, 54, lv_color_hex(0x5A1E1E), LV_SYMBOL_CLOSE);
  dm.ok = dmRoundBtn(dm.ov, 128, -40, 54, lv_color_hex(0x1F7A3A), LV_SYMBOL_OK);
  dm.title = label(dm.ov, &lv_font_montserrat_20, C_TXT, 0, -130);
  lv_label_set_recolor(dm.title, true);
  dm.kind = label(dm.ov, &lv_font_montserrat_14, C_MUTED, 0, -102);
  dm.val = label(dm.ov, &font_num76, C_TXT, 0, -48);
  dm.sub = label(dm.ov, &lv_font_montserrat_14, C_ACCENT, 0, 12);
  lv_label_set_recolor(dm.sub, true);
  lv_obj_set_width(dm.sub, 200);
  lv_obj_set_style_text_align(dm.sub, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(dm.sub, LV_LABEL_LONG_WRAP);
  refreshDmg();
}

static void applyChange(uint8_t pl, uint8_t field, int16_t delta, uint32_t now) {
  G->seal();
  int a = G->adjust(pl, field, delta, now);
  if (a) link_local_change(pl, field, a, now);
  G->seal();
}

static void applyDamage(uint32_t now) {
  bool newlyOut = false;
  int hits = 0;
  DmgResult r = dmCompute();
  for (int t = 0; t < G->s.nPlayers; t++) {
    if (dm.tgt == TGT_ALL ? (t == dm.att || G->isOut(t)) : t != dm.tgt) continue;
    bool wasOut = G->isOut(t);
    if (r.cmd) {
      applyChange(t, F_CMD0 + dm.att * 2 + (dm.cmd == 2), r.cmd, now);   // also costs that much life...
      if (dm.infect) applyChange(t, F_LIFE, r.cmd, now);                // ...unless it was infect damage
    }
    if (r.life && !(r.cmd && !dm.infect)) applyChange(t, F_LIFE, r.life, now);
    if (r.poison) applyChange(t, F_POISON, r.poison, now);
    if (!wasOut && G->isOut(t)) newlyOut = true;
    hits++;
  }
  if (r.gain && hits) applyChange(dm.att, F_LIFE, r.gain * hits, now);   // gains what was dealt / drained in total
  haptic(newlyOut ? Buzz::Alert : Buzz::Long);
  closeDmg();
}

static void dmgKnob(int d, uint32_t now) {
  int step = (dm.infect && dmIsDamage()) ? 1 : (G->s.step > 1 ? G->s.step : 1);
  if (step > 1 && now - lastDetentMs < 45) step *= 10;
  int v = dm.amt + d * step;
  if (v < 1) v = 1;
  if (v > 9999) v = 9999;
  if (v == dm.amt) { haptic(Buzz::Edge); return; }
  dm.amt = v;
  dm.touched = now;
  if (dm.tip >= 0 && dm.tipUntil) dm.tip = -1;
  haptic(Buzz::Tick);
  refreshDmg();
}

// 0..n-1 effect buttons, DM_HIT_OK, DM_HIT_CANCEL, or -1.
enum { DM_HIT_OK = 100, DM_HIT_CANCEL = 101 };
static int dmHit(int16_t x, int16_t y) {
  auto near = [&](lv_obj_t* o, int r) {
    lv_area_t a; lv_obj_get_coords(o, &a);
    int cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
  };
  if (near(dm.ok, 40)) return DM_HIT_OK;
  if (near(dm.cancel, 40)) return DM_HIT_CANCEL;
  for (int k = 0; k < dm.n; k++) if (near(dm.btn[k], 34)) return k;
  return -1;
}

static void dmgDown(int16_t x, int16_t y, uint32_t now) {
  int h = dmHit(x, y);
  if (h >= 0 && h < dm.n) { dmShowTip(h, 0); refreshDmg(); }
}

static void dmgUp(uint32_t now) {
  if (dm.tip >= 0 && !dm.tipUntil) { dm.tipUntil = now + 1500; }
}

static void dmgTap(int16_t x, int16_t y, uint32_t now) {
  dm.touched = now;
  int h = dmHit(x, y);
  if (h == DM_HIT_OK) { applyDamage(now); return; }
  if (h == DM_HIT_CANCEL) { haptic(Buzz::Press); closeDmg(); return; }
  if (h < 0) { haptic(Buzz::Edge); return; }
  uint8_t it = dm.item[h];
  if (!dmEnabled(it)) { haptic(Buzz::Edge); dmShowTip(h, now + 2000); refreshDmg(); return; }
  haptic(Buzz::Press);
  switch (it) {
    case DM_CMD: dm.cmd = (dm.cmd + 1) % 3; break;
    case DM_INFECT: dm.infect = !dm.infect; break;
    case DM_TOXIC: dm.toxic = (dm.toxic + 1) % 4; break;
    case DM_LINK: dm.lifelink = !dm.lifelink; break;
    case DM_DOUBLE: dm.dbl = !dm.dbl; break;
    case DM_LOSS: dm.loss = (dm.loss + 1) % 3; break;
  }
  dmShowTip(h, now + 1800);
  refreshDmg();
}

static void dmgTick(uint32_t now) {
  if (dm.ov && dm.tip >= 0 && dm.tipUntil && (int32_t)(now - dm.tipUntil) > 0) { dm.tip = -1; refreshDmg(); }
}

static void refreshGame(uint32_t now) {
  if (dm.ov) refreshDmg();
  else if (rg.ov) refreshRing(now);
  else if (gs.view == View::Arena) refreshArena(now);
  else refreshSolo(now);
}

static void showGame() {
  if (roll.on) {   // screen rebuilt mid-spin: settle the roll now
    lv_anim_del(gs.ptr, hubAnimCb);
    rollSettle(millis());
  }
  cur = Scr::Game;
  if (G->s.sel >= G->s.nPlayers) G->s.sel = 0;
  if (!mine(G->s.sel) && firstMine() >= 0) G->s.sel = firstMine();
  rg.ov = nullptr;
  dm.ov = nullptr;
  arrowFg = arrowBg = nullptr;
  arrowFrom = arrowTgt = -1;
  newRoot();
  if (G->s.nPlayers == 1) gs.view = View::Solo;
  gs.field = F_LIFE;
  if (gs.view == View::Arena) buildArena(); else buildSolo();
  refreshGame(millis());
  if (su.pendingRoll && gs.view == View::Arena) { su.pendingRoll = false; startRoll(); }   // new game: who goes first?
}

static void selectPlayer(int i) {
  int n = G->s.nPlayers;
  i = (i % n + n) % n;
  if (!mine(i)) return;   // other dials' players are view-only here
  if (i == G->s.sel) return;
  G->s.sel = i;
  G->seal();
  gs.field = F_LIFE;
  G->dirty = true;
}

static void gameKnob(int d, uint32_t now) {
  if (dm.ov) { dmgKnob(d, now); return; }
  uint8_t sel = G->s.sel;
  const PresetDef& P = G->preset();
  int step = 1;
  if (gs.field == F_LIFE) {
    step = G->s.step;
    if (P.fastStep > step && now - lastDetentMs < 45) step = P.fastStep;
  }
  bool wasOut = G->isOut(sel);
  int applied = G->adjust(sel, gs.field, d * step, now);
  gs.fieldTouchedMs = now;
  if (!applied) { haptic(Buzz::Edge); return; }
  link_local_change(sel, gs.field, applied, now);
  if (!wasOut && G->isOut(sel)) haptic(Buzz::Alert);
  else if (G->isWinner(sel)) haptic(Buzz::Alert);
  else haptic(Buzz::Tick);
  refreshGame(now);
}

static uint32_t hubTapMs = 0;   // first tap of a possible double tap on the hub
static int arenaHit(int16_t x, int16_t y) {
  float dx = x - LCD_W / 2, dy = y - LCD_H / 2;
  if (sqrtf(dx * dx + dy * dy) < 70) return -1;   // hub
  float a = atan2f(dy, dx) * RAD_TO_DEG;
  int n = G->s.nPlayers;
  float best = 999; int bi = 0;
  for (int i = 0; i < n; i++) {
    float diff = fabsf(fmodf(a - seatAngle(i, n) + 540.0f, 360.0f) - 180.0f);
    if (diff < best) { best = diff; bi = i; }
  }
  return bi;
}

static void gameGesture(const GestEvt& e, uint32_t now) {
  if (dm.ov) {
    if (e.g == Gest::Tap) dmgTap(e.x, e.y, now);
    else if (e.g == Gest::Long) { if (dmHit(e.x, e.y) < 0) { haptic(Buzz::Press); closeDmg(); } }   // holding an icon shows its name
    else if (e.g == Gest::SwipeR) { haptic(Buzz::Press); closeDmg(); }
    if (!dm.ov && cur == Scr::Game) refreshGame(now);
    return;
  }
  // Drag from one colour to another = that player deals damage to the other.
  if (gs.view == View::Arena && (e.g == Gest::SwipeL || e.g == Gest::SwipeR || e.g == Gest::SwipeU || e.g == Gest::SwipeD)) {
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
  if (rg.ov) {
    if (e.g == Gest::Tap) ringTap(e.x, e.y, now);
    else if (e.g == Gest::Long || e.g == Gest::SwipeD || e.g == Gest::SwipeU) { haptic(Buzz::Press); closeRing(); }
    if (!rg.ov && cur == Scr::Game) refreshGame(now);   // the tap may have left the game screen (NAME)
    return;
  }
  switch (e.g) {
    case Gest::Tap:
      if (gs.view == View::Arena) {
        int h = arenaHit(e.x, e.y);
        if (h < 0) {
          if (roll.on) haptic(Buzz::Edge);
          else if (gameWinner() != NOBODY && link_mode() != LINK_JOIN) { showMenu(); playAgainPrompt(now); }   // straight to "Play again?"
          else if (turnsOn()) {   // single tap the hub: pass the turn (after a short wait); double tap: menu
            if (hubTapMs && now - hubTapMs < 350) { hubTapMs = 0; haptic(Buzz::Press); showMenu(); }
            else hubTapMs = now;
          } else { haptic(Buzz::Press); showMenu(); }
        }
        else if (!mine(h)) haptic(Buzz::Edge);   // other dials' players are view-only here
        else {
          // Double tap a seat for its counter ring: a single tap (or a short slip while
          // dragging an arrow) only selects, so the ring never opens by accident.
          static uint32_t lastTapMs = 0;
          static int lastTapSeat = -1;
          bool dbl = h == lastTapSeat && now - lastTapMs < 450;
          lastTapSeat = dbl ? -1 : h;
          lastTapMs = now;
          if (dbl) { selectPlayer(h); haptic(Buzz::Press); openRing(now); }
          else if (h != G->s.sel) { selectPlayer(h); haptic(Buzz::Press); refreshGame(now); }
          else haptic(Buzz::Tick);
        }
      } else {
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
        gs.view = gs.view == View::Arena ? View::Solo : View::Arena;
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

// ---------------------------------------------------------------- menu
enum MenuId : uint8_t { M_BACK, M_VIEW, M_UNDO, M_HISTORY, M_MONARCH, M_DAYNIGHT, M_RESTART, M_NEW, M_BRIGHT, M_HAPTIC,
                        M_FACE, M_DIM, M_BATT, M_LINK, M_SEAT, M_LEAVE, M_DIALNAME, M_PIN, M_SETTINGS, M_ADDDIAL, M_TAKEOVER, M_SOLO, M_FINDTABLE, M_NAMES, M_ROLL, M_PASS, M_ENDTURNS, M_TURNLIMIT, M_TIMER };
static struct {
  Wheel wheel;
  uint8_t ids[16];
  int n = 0;
  bool editing = false;
  bool confirm = false;
  bool settingsOnly = false;
  bool fromGame = false;       // settings opened from the in-game menu: Back returns there
  lv_obj_t* cog = nullptr;
  lv_obj_t* leave = nullptr;
  lv_obj_t* again = nullptr;
  lv_obj_t* cf = nullptr;      // "are you sure?" overlay
  uint8_t cfId = 0;   // opened from the home screen: settings only, Back = home
} mn;

static const char* HAPTIC_NAMES[4] = {"Off", "Light", "Medium", "Strong"};
static const uint8_t DIM_STEPS[] = {0, 1, 2, 5, 10, 30};

static void menuItem(int i, char* out, int n) {
  char f[24];
  switch (mn.ids[i]) {
    case M_BACK: snprintf(out, n, mn.settingsOnly ? "Back" : "Back to game"); break;
    case M_SETTINGS: snprintf(out, n, LV_SYMBOL_SETTINGS "  Dial settings"); break;
    case M_VIEW: snprintf(out, n, gs.view == View::Arena ? "Single-player view" : "All-players view"); break;
    case M_UNDO: {
      const Event* e = G->lastEvent();
      if (!e) { snprintf(out, n, "Undo  (empty)"); break; }
      if (e->field == F_MONARCH || e->field == F_DAYNIGHT) { G->fieldName(e->field, f, sizeof f); snprintf(out, n, "Undo  %s", f); break; }
      G->fieldName(e->field, f, sizeof f);
      snprintf(out, n, e->delta > 0 ? "Undo  P%d %s +%d" : "Undo  P%d %s %d", e->player + 1, f, e->delta);
      break;
    }
    case M_HISTORY: snprintf(out, n, "History (%d)", G->s.logCount); break;
    case M_MONARCH:
      if (G->s.monarch == G->s.sel) snprintf(out, n, "Monarch: remove");
      else snprintf(out, n, "Monarch: P%d", G->s.sel + 1);
      break;
    case M_DAYNIGHT: snprintf(out, n, "Day / Night: %s", G->s.dayNight == 0 ? "-" : G->s.dayNight == 1 ? "Day" : "Night"); break;
    case M_RESTART: snprintf(out, n, "Play again"); break;
    case M_NEW: snprintf(out, n, "New game..."); break;
    case M_LEAVE: snprintf(out, n, link_mode() == LINK_JOIN ? "Leave table" : "Leave game"); break;
    case M_ADDDIAL: snprintf(out, n, "Add another dial"); break;
    case M_FINDTABLE: snprintf(out, n, "Find table..."); break;
    case M_NAMES: snprintf(out, n, "Saved names (%d)", roster.count); break;
    case M_ROLL: snprintf(out, n, G->s.turn == NOBODY ? "Roll for first player" : "Re-roll first player"); break;
    case M_PASS: snprintf(out, n, "Pass turn"); break;
    case M_ENDTURNS: snprintf(out, n, "Stop tracking turns"); break;
    case M_TIMER: snprintf(out, n, "Turn timer: %s", G->timerHidden() ? "Off" : "On"); break;
    case M_TURNLIMIT:
      if (G->turnLimit()) snprintf(out, n, "Turn limit: %d min", G->turnLimit()); else snprintf(out, n, "Turn limit: None");
      break;
    case M_TAKEOVER: snprintf(out, n, "Take over hosting"); break;
    case M_SOLO: snprintf(out, n, "Keep game here only"); break;
    case M_BRIGHT: snprintf(out, n, "Brightness %d%%", S->brightness); break;
    case M_HAPTIC: snprintf(out, n, "Haptics: %s", HAPTIC_NAMES[S->haptics]); break;
    case M_FACE: snprintf(out, n, "Face seats: %s", S->faceText ? "On" : "Off"); break;
    case M_DIM: if (S->dimMinutes) snprintf(out, n, "Auto-dim: %d min", S->dimMinutes); else snprintf(out, n, "Auto-dim: Off"); break;
    case M_DIALNAME: snprintf(out, n, "Name: %s", S->dialName); break;
    case M_PIN: snprintf(out, n, S->hostPin[0] ? "Table PIN: On" : "Table PIN: Off"); break;
    case M_BATT: snprintf(out, n, "Battery %d%%  %.2fV", power_pct(), power_mv() / 1000.0f); break;
    case M_LINK: link_status(f, sizeof f); snprintf(out, n, "Link: %s", f); break;
    case M_SEAT:
      if (!S->seatMask) snprintf(out, n, "My players: All");
      else {
        int l = snprintf(out, n, "My players:");
        for (int i = 0; i < MAXP && l < n; i++) if ((S->seatMask >> i) & 1) l += snprintf(out + l, n - l, " P%d", i + 1);
      }
      break;
  }
}

constexpr int MN_TOPX = 100, MN_TOPY = -118, MN_TOPR = 34, MN_AGAINY = -140;
static lv_obj_t* topBtn(int x, lv_color_t bg, const char* sym) {
  lv_obj_t* b = box(root);
  lv_obj_set_size(b, 46, 46);
  lv_obj_align(b, LV_ALIGN_CENTER, x, MN_TOPY);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(b, bg, 0);
  label(b, &lv_font_montserrat_20, C_TXT, 0, 0, sym);
  return b;
}

static void confirmShow(uint8_t id) {
  const char *t = "", *m = "", *yes = "Yes";
  switch (id) {
    case M_LEAVE:
      if (link_mode() == LINK_JOIN) { t = "Leave this table?"; m = "The game carries on for the other dials."; }
      else if (link_mode() == LINK_HOST) { t = "Leave this game?"; m = "You're hosting. Another dial can use Take over hosting to keep playing."; }
      else { t = "Leave this game?"; m = "You can pick it up again with Resume on the home screen."; }
      yes = "Leave";
      break;
    case M_RESTART:
      t = "Play again?";
      m = G->s.nPlayers > 1 ? "Same game and players, back to starting life, then roll for who goes first."
                            : "Back to starting life.";
      yes = "Play again";
      break;
    case M_TAKEOVER: t = "Take over hosting?"; m = "For when the host dial is leaving. The other dials will follow this one."; yes = "Take over"; break;
    case M_SOLO: t = "Keep the game here only?"; m = "This dial stops syncing and controls every player."; yes = "Unlink"; break;
  }
  mn.cfId = id;
  mn.cf = box(root);
  lv_obj_set_size(mn.cf, LCD_W, LCD_H);
  lv_obj_center(mn.cf);
  lv_obj_set_style_radius(mn.cf, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(mn.cf, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(mn.cf, lv_color_black(), 0);
  label(mn.cf, &lv_font_montserrat_20, C_TXT, 0, -62, t);
  lv_obj_t* l = label(mn.cf, &lv_font_montserrat_14, C_MUTED, 0, -12, m);
  lv_obj_set_width(l, 250);
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  for (int k = 0; k < 2; k++) {
    lv_obj_t* b = box(mn.cf);
    lv_obj_set_size(b, 124, 56);
    lv_obj_align(b, LV_ALIGN_CENTER, k ? 68 : -68, 62);
    lv_obj_set_style_radius(b, 28, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, k ? lv_color_hex(0xA02828) : lv_color_hex(0x333333), 0);
    label(b, &lv_font_montserrat_20, C_TXT, 0, 0, k ? yes : "Cancel");
  }
  haptic(Buzz::Press);
}

static void confirmClose() {
  if (mn.cf) { lv_obj_del(mn.cf); mn.cf = nullptr; }
}

static void showMenu(bool settingsOnly) {
  cur = Scr::Menu;
  newRoot();
  mn.n = 0; mn.editing = false; mn.confirm = false;
  mn.settingsOnly = settingsOnly;
  mn.cog = mn.leave = mn.cf = mn.again = nullptr;
  const PresetDef& P = G->preset();
  mn.ids[mn.n++] = M_BACK;
  if (settingsOnly) {
    mn.ids[mn.n++] = M_NAMES;
    mn.ids[mn.n++] = M_DIALNAME;
    mn.ids[mn.n++] = M_PIN;
    mn.ids[mn.n++] = M_BRIGHT;
    mn.ids[mn.n++] = M_HAPTIC;
    mn.ids[mn.n++] = M_FACE;
    mn.ids[mn.n++] = M_DIM;
    mn.ids[mn.n++] = M_BATT;
    label(root, &lv_font_montserrat_14, C_ACCENT, 0, -150, "SETTINGS");
    wheelBuild(mn.wheel, root, mn.n, menuItem, 1);
    wheelDraw(mn.wheel);
    return;
  }
  if (G->s.nPlayers > 1) mn.ids[mn.n++] = M_VIEW;
  mn.ids[mn.n++] = M_UNDO;
  mn.ids[mn.n++] = M_HISTORY;
  if (G->s.nPlayers > 1) {
    if (G->s.turn != NOBODY) mn.ids[mn.n++] = M_PASS;
    mn.ids[mn.n++] = M_ROLL;
    if (G->s.turn != NOBODY) {
      mn.ids[mn.n++] = M_TIMER;
      if (!G->timerHidden()) mn.ids[mn.n++] = M_TURNLIMIT;
      mn.ids[mn.n++] = M_ENDTURNS;
    }
  }
  if (P.flags & PF_MONARCH) mn.ids[mn.n++] = M_DAYNIGHT;   // monarch lives in each player's ring
  if (link_mode() != LINK_JOIN) {   // joined dials follow the host's game
    mn.ids[mn.n++] = M_RESTART;
    mn.ids[mn.n++] = M_NEW;
  }
  // Dials can come and go mid-game: share this game, hand hosting over, or keep it here alone.
  if (link_mode() == LINK_OFF) mn.ids[mn.n++] = M_ADDDIAL;
  else mn.ids[mn.n++] = M_LINK;
  if (link_mode() == LINK_JOIN && !link_connected()) mn.ids[mn.n++] = M_FINDTABLE;
  if (link_mode() == LINK_JOIN) mn.ids[mn.n++] = M_TAKEOVER;
  if (link_mode() != LINK_OFF) mn.ids[mn.n++] = M_SOLO;
  if (link_mode() == LINK_JOIN) mn.ids[mn.n++] = M_LEAVE;
  if (link_mode() != LINK_OFF) mn.ids[mn.n++] = M_SEAT;
  mn.ids[mn.n++] = M_SETTINGS;
  // Top row: leave (left), play again (middle, not on joined dials: the host restarts), settings (right).
  if (link_mode() != LINK_JOIN) {
    mn.again = box(root);
    lv_obj_set_size(mn.again, 42, 42);
    lv_obj_align(mn.again, LV_ALIGN_CENTER, 0, MN_AGAINY);
    lv_obj_set_style_radius(mn.again, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(mn.again, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(mn.again, lv_color_hex(0x1F5130), 0);
    label(mn.again, &lv_font_montserrat_20, C_TXT, 0, 0, LV_SYMBOL_REFRESH);
  } else {
    label(root, &lv_font_montserrat_14, C_ACCENT, 0, -150, "MENU");
  }
  // Either side of the title: leave the game (asks first) and the dial's own settings.
  mn.cog = topBtn(MN_TOPX, lv_color_hex(0x2A2A2A), LV_SYMBOL_SETTINGS);
  mn.leave = topBtn(-MN_TOPX, lv_color_hex(0x6A1E1E), LV_SYMBOL_HOME);
  wheelBuild(mn.wheel, root, mn.n, menuItem, 1);
  wheelDraw(mn.wheel);
}

static void menuKnob(int d) {
  uint8_t id = mn.ids[mn.wheel.idx];
  if (mn.editing && id == M_BRIGHT) {
    int b = S->brightness + d * 5;
    b = b < 5 ? 5 : b > 100 ? 100 : b;
    if (b == S->brightness) { haptic(Buzz::Edge); return; }
    S->brightness = b; g_settingsDirty = true;
    ui_apply_brightness();
    haptic(Buzz::Tick);
    wheelDraw(mn.wheel);
    return;
  }
  mn.confirm = false;
  wheelMove(mn.wheel, d);
}

static void playAgainPrompt(uint32_t now) { menuTap(now, M_RESTART); }

static void menuTap(uint32_t now, int forceId) {
  uint8_t id = forceId >= 0 ? forceId : mn.ids[mn.wheel.idx];
  bool ok = mn.confirm;        // set only by the "are you sure?" screen
  mn.confirm = false;
  haptic(Buzz::Press);
  switch (id) {
    case M_BACK: if (mn.settingsOnly) { if (mn.fromGame) showMenu(); else showStart(); } else showGame(); return;
    case M_SETTINGS: mn.fromGame = true; showMenu(true); return;
    case M_VIEW: gs.view = gs.view == View::Arena ? View::Solo : View::Arena; showGame(); return;
    case M_UNDO:
      {
        const Event* e = G->lastEvent();
        Event ev = e ? *e : Event{};
        if (e && G->undo()) {
          gs.field = F_LIFE;
          if (ev.field == F_MONARCH) link_local_abs(F_MONARCH, G->s.monarch, now);
          else if (ev.field == F_DAYNIGHT) link_local_abs(F_DAYNIGHT, G->s.dayNight, now);
          else if (ev.field == F_TURN) {   // put the turn back on every dial
            if (G->s.turn == NOBODY) link_local_turn(0, 3, now);
            else link_local_turn(G->s.turn, (int16_t)(16 + (G->s.turnNum > 30000 ? 30000 : G->s.turnNum)), now);
          }
          else link_local_change(ev.player, ev.field, -ev.delta, now);
        } else haptic(Buzz::Edge);
      }
      break;
    case M_HISTORY: showHistory(); return;
    case M_MONARCH: G->setMonarch(G->s.sel, now); link_local_abs(F_MONARCH, G->s.monarch, now); break;
    case M_DAYNIGHT: G->cycleDayNight(now); link_local_abs(F_DAYNIGHT, G->s.dayNight, now); break;
    case M_LINK: break;   // status only
    case M_FINDTABLE: link_forget(); showJoining(); return;
    case M_NAMES: nm.edit = -1; showRoster(); return;
    case M_ROLL:
      if (G->s.nPlayers > 1) gs.view = View::Arena;
      showGame();
      startRoll();
      return;
    case M_PASS: passTurn(now); showGame(); return;
    case M_ENDTURNS: G->stopTurns(now); link_local_turn(0, 3, now); showGame(); return;
    case M_TIMER: {
      G->s.timerCfg ^= 0x80; G->dirty = true;       // the game's setting: every linked dial follows
      link_local_change(0, F_TIMERCFG, G->s.timerCfg, now);
      int keep = mn.wheel.idx;
      showMenu(mn.settingsOnly);                 // the limit row comes and goes with the timer
      mn.wheel.idx = keep < mn.n ? keep : mn.n - 1;
      wheelDraw(mn.wheel);
      return;
    }
    case M_TURNLIMIT: {
      static const uint8_t opts[] = {0, 1, 2, 3, 5, 10};
      int k = 0;
      for (int i = 0; i < 6; i++) if (opts[i] == G->turnLimit()) k = i;
      G->s.timerCfg = (G->s.timerCfg & 0x80) | opts[(k + 1) % 6];
      G->dirty = true;
      link_local_change(0, F_TIMERCFG, G->s.timerCfg, now);
      break;
    }
    case M_ADDDIAL:
      // This game becomes a table; other dials join it from Multi-dial > Join, mid-game is fine.
      S->linkMode = LINK_HOST; g_settingsDirty = true;
      link_set_identity(S->dialName, S->hostPin);
      link_begin(G, LINK_HOST, S->seatMask);
      showSeats(true);
      return;
    case M_TAKEOVER: {
      if (!ok) { confirmShow(id); return; }
      // Keep the table's PIN so the other dials can follow us automatically.
      cpyStr(S->hostPin, link_join_pin(), sizeof S->hostPin);
      // We also take the leaving host's players (owner 1), so nobody is left without a dial.
      if (S->seatMask) {
        for (int i = 0; i < G->s.nPlayers; i++) if (link_owner(i) == 1 || link_owner(i) == 0) S->seatMask |= 1 << i;
        if (S->seatMask == (1 << G->s.nPlayers) - 1) S->seatMask = 0;   // everyone: same as "All players"
      }
      storage_clear_join();
      S->linkMode = LINK_HOST; g_settingsDirty = true;
      link_set_identity(S->dialName, S->hostPin);
      link_begin(G, LINK_HOST, S->seatMask);
      haptic(Buzz::Long);
      showGame();
      return;
    }
    case M_SOLO:
      if (!ok) { confirmShow(id); return; }
      if (link_mode() == LINK_JOIN) storage_clear_join();
      S->linkMode = LINK_OFF; S->seatMask = 0; g_settingsDirty = true;
      link_begin(G, LINK_OFF, 0);
      haptic(Buzz::Long);
      showGame();
      return;
    case M_SEAT: showSeats(); return;
    case M_RESTART:
      if (!ok) { confirmShow(id); return; }
      {
        uint8_t cfg = G->s.timerCfg;
        G->reset();
        G->s.timerCfg = cfg;                          // keep the table's turn-clock choice
        link_new_game();
        gs.field = F_LIFE;
        su.pendingRoll = G->s.nPlayers > 1;           // who goes first this time?
        if (su.pendingRoll) gs.view = View::Arena;
        showGame();
      }
      return;
    case M_NEW: showStart(); return;
    case M_LEAVE:
      if (!ok) { confirmShow(id); return; }
      if (link_mode() == LINK_JOIN) link_forget();
      else if (link_mode() == LINK_HOST) {   // stop hosting; the others can take over
        S->linkMode = LINK_OFF; S->seatMask = 0; g_settingsDirty = true;
        link_begin(G, LINK_OFF, 0);
      }
      showStart();
      return;
    case M_DIALNAME: showKeys(KB_DIAL, true); return;
    case M_PIN:
      if (S->hostPin[0]) {
        S->hostPin[0] = 0; g_settingsDirty = true;
        link_set_identity(S->dialName, S->hostPin);
        break;
      }
      showKeys(KB_HOSTPIN, true);
      return;
    case M_BRIGHT: mn.editing = !mn.editing; wheelSetEditing(mn.wheel, mn.editing); break;
    case M_HAPTIC: S->haptics = (S->haptics + 1) % 4; haptic_set_level(S->haptics); g_settingsDirty = true; haptic(Buzz::Press); break;
    case M_FACE: S->faceText = !S->faceText; g_settingsDirty = true; break;
    case M_DIM: {
      int k = 0;
      for (unsigned j = 0; j < sizeof DIM_STEPS; j++) if (DIM_STEPS[j] == S->dimMinutes) k = j;
      S->dimMinutes = DIM_STEPS[(k + 1) % sizeof DIM_STEPS]; g_settingsDirty = true;
      break;
    }
    default: break;
  }
  wheelDraw(mn.wheel);
}

// ---------------------------------------------------------------- history
static Wheel hw_;
static void histItem(int i, char* out, int n) {
  const Event* e = G->eventAt(i);
  if (!e) { out[0] = 0; return; }
  char f[24];
  G->fieldName(e->field, f, sizeof f);
  unsigned m = e->t / 60, s = e->t % 60;
  if (e->field == F_MONARCH) snprintf(out, n, "%u:%02u  MONARCH P%d", m, s, e->player + 1);
  else if (e->field == F_DAYNIGHT) snprintf(out, n, "%u:%02u  DAY/NIGHT", m, s);
  else snprintf(out, n, e->delta > 0 ? "%u:%02u P%d %s +%d >%d" : "%u:%02u P%d %s %d >%d", m, s, e->player + 1, f, e->delta, e->after);
}

static void showHistory() {
  cur = Scr::History;
  newRoot();
  label(root, &lv_font_montserrat_14, C_ACCENT, 0, -150, "HISTORY");
  if (!G->s.logCount) { label(root, &lv_font_montserrat_20, C_MUTED, 0, 0, "Nothing yet"); return; }
  wheelBuild(hw_, root, G->s.logCount, histItem, 0);
  for (int k = 0; k < WSLOTS; k++) setFont(hw_.lbl[k], k == 2 ? &lv_font_montserrat_20 : &lv_font_montserrat_14);
  lv_obj_set_width(hw_.lbl[2], 280);
  wheelDraw(hw_);
}

// ---------------------------------------------------------------- names (saved roster + round keyboard)


static void rosterUse(const char* s) {
  if (!s[0]) return;
  int at = -1;
  for (int i = 0; i < roster.count; i++) if (!strcmp(roster.names[i], s)) at = i;
  int last = at >= 0 ? at : (roster.count < ROSTER_N ? roster.count++ : ROSTER_N - 1);
  for (int i = last; i > 0; i--) memcpy(roster.names[i], roster.names[i - 1], NAME_LEN);   // move to front
  strncpy(roster.names[0], s, NAME_LEN - 1);
  roster.names[0][NAME_LEN - 1] = 0;
  storage_save_roster(roster);
}

static void assignName(const char* s, uint32_t now) {
  G->setName(nm.player, s);
  rosterUse(s);
  link_local_name(nm.player);
  haptic(Buzz::Long);
  showGame();
}

static void namesItem(int i, char* out, int n) {
  if (i == 0) snprintf(out, n, "+ New name");
  else if (i <= roster.count) snprintf(out, n, "%s", roster.names[i - 1]);
  else if (i == roster.count + 1) snprintf(out, n, "No name");
  else snprintf(out, n, "Back");
}

static void showNames(uint8_t player) {
  cur = Scr::Names;
  nm.manage = false;
  nm.player = player;
  newRoot();
  char t[32];
  snprintf(t, sizeof t, "NAME FOR PLAYER %d", player + 1);
  label(root, &lv_font_montserrat_14, pcol(player), 0, -150, t);
  wheelBuild(nm.wheel, root, roster.count + 3, namesItem, roster.count ? 1 : 0);
  wheelDraw(nm.wheel);
}

// ---- Settings > Saved names: add, rename, delete
static void rosterItem(int i, char* out, int n) {
  if (nm.edit >= 0) {
    if (i == 0) snprintf(out, n, "Rename");
    else if (i == 1) snprintf(out, n, nm.delConfirm ? "Tap again to delete" : "Delete");
    else snprintf(out, n, "Back");
    return;
  }
  if (i == 0) snprintf(out, n, "+ Add name");
  else if (i <= roster.count) snprintf(out, n, "%s", roster.names[i - 1]);
  else snprintf(out, n, "Back");
}

static void showRoster(int focus) {
  cur = Scr::Names;
  nm.manage = true;
  nm.delConfirm = false;
  newRoot();
  char t[40];
  if (nm.edit >= 0) snprintf(t, sizeof t, "%s", roster.names[nm.edit]);
  else snprintf(t, sizeof t, "SAVED NAMES (%d/%d)", roster.count, ROSTER_N);
  label(root, &lv_font_montserrat_14, C_ACCENT, 0, -150, t);
  int cnt = nm.edit >= 0 ? 3 : roster.count + 2;
  wheelBuild(nm.wheel, root, cnt, rosterItem, focus >= 0 && focus < cnt ? focus : 0);
  wheelDraw(nm.wheel);
}

static void rosterSave(const char* s) {
  if (nm.kbEdit >= 0 && nm.kbEdit < roster.count) {
    cpyStr(roster.names[nm.kbEdit], s, NAME_LEN);
  } else {
    if (roster.count >= ROSTER_N) roster.count = ROSTER_N - 1;   // full: drop the oldest (last)
    for (int i = roster.count; i > 0; i--) memcpy(roster.names[i], roster.names[i - 1], NAME_LEN);
    cpyStr(roster.names[0], s, NAME_LEN);
    roster.count++;
  }
  storage_save_roster(roster);
}

static void rosterTap() {
  int i = nm.wheel.idx;
  haptic(Buzz::Press);
  if (nm.edit >= 0) {
    if (i == 0) { nm.kbEdit = nm.edit; showKeys(KB_ROSTER, true); }
    else if (i == 1) {
      if (!nm.delConfirm) { nm.delConfirm = true; wheelDraw(nm.wheel); return; }
      for (int k = nm.edit; k < roster.count - 1; k++) memcpy(roster.names[k], roster.names[k + 1], NAME_LEN);
      roster.count--;
      storage_save_roster(roster);
      haptic(Buzz::Long);
      int back = nm.edit + 1;
      nm.edit = -1;
      showRoster(back < roster.count + 1 ? back : roster.count);
    } else { int back = nm.edit + 1; nm.edit = -1; showRoster(back); }
    return;
  }
  if (i == 0) { nm.kbEdit = -1; showKeys(KB_ROSTER, true); }
  else if (i <= roster.count) { nm.edit = i - 1; showRoster(0); }
  else { nm.manage = false; showMenu(true); }
}

static void rosterBack() {
  if (nm.edit >= 0) { int back = nm.edit + 1; nm.edit = -1; showRoster(back); }
  else { nm.manage = false; showMenu(true); }
}

static void namesTap(uint32_t now) {
  if (nm.manage) { rosterTap(); return; }
  int i = nm.wheel.idx;
  haptic(Buzz::Press);
  if (i == 0) showKeys(KB_PLAYER);
  else if (i <= roster.count) { char s[NAME_LEN]; memcpy(s, roster.names[i - 1], NAME_LEN); assignName(s, now); }
  else if (i == roster.count + 1) assignName("", now);
  else showGame();
}

// Round keyboard: keys around the edge. Tap a key, or turn the knob and tap the middle.
// Letters for player / dial names, digits for table PINs.
static const char* LETTERS[] = {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P",
                                "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z", "-", "_", LV_SYMBOL_BACKSPACE,
                                LV_SYMBOL_OK};
static const char* DIGITS[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, LV_SYMBOL_OK};
constexpr int MAXKEYS = 30;
static struct {
  char buf[NAME_LEN];
  int hl, n;
  const char** keys;
  lv_obj_t* btn[MAXKEYS];
  lv_obj_t* text;
  uint8_t mode;
  bool fromSettings;
  uint8_t joinMac[6];
  char joinName[NAME_LEN];
} kb;

static bool kbPin() { return kb.mode == KB_HOSTPIN || kb.mode == KB_JOINPIN; }
static float keyAngle(int k) { return -90.0f + k * 360.0f / kb.n; }

static void keysHighlight(int k) {
  lv_obj_set_style_border_color(kb.btn[kb.hl], lv_color_black(), 0);
  kb.hl = ((k % kb.n) + kb.n) % kb.n;
  lv_obj_set_style_border_color(kb.btn[kb.hl], C_ACCENT, 0);
}

static void keysText() {
  char b[NAME_LEN + 8];
  if (kbPin()) {
    int len = strlen(kb.buf), l = 0;
    for (int i = 0; i < 4; i++) l += snprintf(b + l, sizeof b - l, "%c%s", i < len ? kb.buf[i] : '_', i < 3 ? " " : "");
  } else {
    snprintf(b, sizeof b, "%s_", kb.buf);
  }
  setText(kb.text, b);
}

static void showKeys(uint8_t mode, bool fromSettings) {
  cur = Scr::Keys;
  kb.mode = mode;
  kb.fromSettings = fromSettings;
  kb.keys = kbPin() ? DIGITS : LETTERS;
  kb.n = kbPin() ? (int)(sizeof DIGITS / sizeof DIGITS[0]) : (int)(sizeof LETTERS / sizeof LETTERS[0]);
  newRoot();
  kb.buf[0] = 0;
  if (mode == KB_DIAL) cpyStr(kb.buf, S->dialName, NAME_LEN);
  if (mode == KB_ROSTER && nm.kbEdit >= 0 && nm.kbEdit < roster.count) cpyStr(kb.buf, roster.names[nm.kbEdit], NAME_LEN);
  int bs = kbPin() ? 54 : 34, rad = kbPin() ? 138 : 158;
  for (int k = 0; k < kb.n; k++) {
    float a = keyAngle(k) * DEG_TO_RAD;
    lv_obj_t* b = box(root);
    lv_obj_set_size(b, bs, bs);
    lv_obj_align(b, LV_ALIGN_CENTER, (int)lroundf(rad * cosf(a)), (int)lroundf(rad * sinf(a)));
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    bool ok = k == kb.n - 1, del = k == kb.n - 2;
    lv_obj_set_style_bg_color(b, ok ? lv_color_hex(0x1F7A3A) : del ? lv_color_hex(0x5A1E1E) : lv_color_hex(0x262626), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, lv_color_black(), 0);
    const char* cap = (!kbPin() && !strcmp(kb.keys[k], "_")) ? "spc" : kb.keys[k];
    label(b, kbPin() ? &lv_font_montserrat_28 : (strlen(cap) > 1 && cap[0] != (char)0xEF ? &lv_font_montserrat_14 : &lv_font_montserrat_20),
          C_TXT, 0, 0, cap);
    kb.btn[k] = b;
  }
  char t[40];
  lv_color_t tc = C_ACCENT;
  switch (mode) {
    case KB_PLAYER: snprintf(t, sizeof t, "PLAYER %d", nm.player + 1); tc = pcol(nm.player); break;
    case KB_DIAL: snprintf(t, sizeof t, "NAME THIS DIAL"); break;
    case KB_ROSTER: snprintf(t, sizeof t, nm.kbEdit >= 0 ? "RENAME" : "NEW SAVED NAME"); break;
    case KB_HOSTPIN: snprintf(t, sizeof t, "CHOOSE A 4-DIGIT PIN"); break;
    default: snprintf(t, sizeof t, "PIN FOR %s", kb.joinName); break;
  }
  label(root, &lv_font_montserrat_14, tc, 0, kbPin() ? -40 : -48, t);
  kb.text = label(root, &lv_font_montserrat_28, C_TXT, 0, kbPin() ? -6 : -10);
  label(root, &lv_font_montserrat_14, C_MUTED, 0, kbPin() ? 30 : 34, kbPin() ? "tap digits" : "tap letters");
  label(root, &lv_font_montserrat_14, C_FAINT, 0, kbPin() ? 50 : 54, "or turn + tap here");
  kb.hl = 0;
  keysHighlight(0);
  keysText();
}

static void showJoining();
static void showLock();
static void startMode(uint8_t mode);

static void keysBack() {
  switch (kb.mode) {
    case KB_PLAYER: showNames(nm.player); break;
    case KB_ROSTER: showRoster(nm.edit >= 0 ? 0 : 0); break;
    case KB_DIAL: showMenu(true); break;
    case KB_HOSTPIN: if (kb.fromSettings) showMenu(true); else showLock(); break;
    default: showJoining(); break;
  }
}

static void keyPress(int k, uint32_t now) {
  int len = strlen(kb.buf);
  if (k == kb.n - 1) {                    // OK
    if (kbPin() && len != 4) { haptic(Buzz::Edge); return; }
    if (!len) { haptic(Buzz::Edge); return; }
    haptic(Buzz::Long);
    switch (kb.mode) {
      case KB_PLAYER: assignName(kb.buf, now); break;
      case KB_ROSTER: {
        rosterSave(kb.buf);
        int back = nm.kbEdit >= 0 ? nm.kbEdit + 1 : 1;
        nm.edit = -1;
        showRoster(back);
        break;
      }
      case KB_DIAL:
        cpyStr(S->dialName, kb.buf, NAME_LEN);
        g_settingsDirty = true;
        link_set_identity(S->dialName, S->hostPin);
        showMenu(true);
        break;
      case KB_HOSTPIN:
        cpyStr(S->hostPin, kb.buf, sizeof S->hostPin);
        g_settingsDirty = true;
        link_set_identity(S->dialName, S->hostPin);
        if (kb.fromSettings) showMenu(true); else startMode(LINK_HOST);
        break;
      default:
        link_join(kb.joinMac, kb.buf);
        showJoining();
        break;
    }
    return;
  }
  if (k == kb.n - 2) {                    // backspace
    if (len) kb.buf[len - 1] = 0; else haptic(Buzz::Edge);
  } else if (len < (kbPin() ? 4 : NAME_LEN - 1)) {
    char c = kb.keys[k][0];
    if (!kbPin()) {
      if (c == '_') c = ' ';
      bool startWord = len == 0 || kb.buf[len - 1] == ' ' || kb.buf[len - 1] == '-';
      if (c != ' ' && c != '-') c = startWord ? c : (char)tolower(c);   // "Swift Otter" style
      if (c == ' ' && (len == 0 || kb.buf[len - 1] == ' ')) { haptic(Buzz::Edge); return; }
    }
    kb.buf[len] = c;
    kb.buf[len + 1] = 0;
  } else haptic(Buzz::Edge);
  haptic(Buzz::Press);
  keysText();
}

static void keysTap(int16_t x, int16_t y, uint32_t now) {
  float dx = x - LCD_W / 2, dy = y - LCD_H / 2;
  if (sqrtf(dx * dx + dy * dy) < (kbPin() ? 95 : 110)) { keyPress(kb.hl, now); return; }
  float a = atan2f(dy, dx) * RAD_TO_DEG;
  int best = 0; float bd = 999;
  for (int k = 0; k < kb.n; k++) {
    float d = fabsf(fmodf(a - keyAngle(k) + 540.0f, 360.0f) - 180.0f);
    if (d < bd) { bd = d; best = k; }
  }
  keysHighlight(best);
  keyPress(best, now);
}

// ---------------------------------------------------------------- "My players" (which players this dial controls)
static Wheel seatsW;
static void seatsItem(int i, char* out, int n) {
  int np = G->s.nPlayers;
  if (i == 0) snprintf(out, n, "%sAll players", S->seatMask == 0 ? LV_SYMBOL_OK " " : "");
  else if (i <= np) {
    char nmb[NAME_LEN + 8];
    displayName(i - 1, nmb, sizeof nmb);
    snprintf(out, n, "%s%s", (S->seatMask >> (i - 1)) & 1 ? LV_SYMBOL_OK " " : "", nmb);
  } else snprintf(out, n, "Done");
}

static bool seatsThenGame = false;
static void showSeats(bool thenGame) {
  cur = Scr::Seats;
  seatsThenGame = thenGame;
  newRoot();
  label(root, &lv_font_montserrat_14, C_ACCENT, 0, -150, "THIS DIAL CONTROLS");
  wheelBuild(seatsW, root, G->s.nPlayers + 2, seatsItem, 1);
  wheelDraw(seatsW);
}

static void seatsTap() {
  int i = seatsW.idx;
  haptic(Buzz::Press);
  if (i == 0) S->seatMask = 0;
  else if (i <= G->s.nPlayers) S->seatMask ^= (1 << (i - 1));
  else { if (seatsThenGame) showGame(); else showMenu(); return; }
  g_settingsDirty = true;
  link_set_seat(S->seatMask);
  if (!mine(G->s.sel) && firstMine() >= 0) G->s.sel = firstMine();
  wheelDraw(seatsW);
}

// ---------------------------------------------------------------- home screen: big tappable sections
struct Sec { const char* icon; const char* title; const char* sub; uint32_t color; bool enabled; };
static struct {
  Sec it[4];
  int n = 0, hl = 0;
  uint8_t kind = 0;   // 0 home, 1 multi-dial, 2 table lock
  lv_obj_t* arcs[4];
} sx;

static float secAngle(int k) { return sx.n == 2 ? (k == 0 ? 270.0f : 90.0f) : 270.0f + k * 90.0f; }

static void secRefresh() {
  for (int k = 0; k < sx.n; k++) {
    lv_color_t base = lv_color_hex(sx.it[k].color);
    lv_color_t c = !sx.it[k].enabled ? lv_color_hex(0x1E1E1E) : k == sx.hl ? base : lv_color_mix(base, lv_color_black(), 90);
    lv_obj_set_style_arc_color(sx.arcs[k], c, LV_PART_MAIN);
  }
}

static void secBuild(const char* hubText) {
  newRoot();
  float half = 180.0f / sx.n;
  for (int k = 0; k < sx.n; k++) {
    float th = secAngle(k);
    int a0 = ((int)lroundf(th - half + 2) + 720) % 360, a1 = ((int)lroundf(th + half - 2) + 720) % 360;
    sx.arcs[k] = arc(root, 360, 132, lv_color_hex(sx.it[k].color), a0, a1);
  }
  for (int k = 0; k < sx.n; k++) {
    float th = secAngle(k) * DEG_TO_RAD;
    float r = sx.n == 2 ? 100.0f : 112.0f;
    int cx = (int)lroundf(r * cosf(th)), cy = (int)lroundf(r * sinf(th));
    lv_color_t tc = sx.it[k].enabled ? C_TXT : C_FAINT;
    label(root, &lv_font_montserrat_28, tc, cx, cy - 26, sx.it[k].icon);
    lv_obj_t* t = label(root, &lv_font_montserrat_20, tc, cx, cy + 6, sx.it[k].title);
    lv_obj_set_width(t, sx.n == 2 ? 240 : 120);
    if (sx.it[k].sub) label(root, &lv_font_montserrat_14, sx.it[k].enabled ? lv_color_hex(0xDDDDDD) : C_FAINT, cx, cy + 32, sx.it[k].sub);
  }
  lv_obj_t* hub = box(root);
  lv_obj_set_size(hub, 96, 96);
  lv_obj_center(hub);
  lv_obj_set_style_radius(hub, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(hub, lv_color_hex(0x0C0C0C), 0);
  lv_obj_set_style_bg_opa(hub, LV_OPA_COVER, 0);
  label(hub, &lv_font_montserrat_14, C_ACCENT, 0, -8, hubText);
  char bt[24];
  battText(bt, sizeof bt);
  label(hub, &lv_font_montserrat_14, (!power_external() && power_pct() <= 10) ? C_DOWN : C_MUTED, 0, 14, bt);
  if (sx.hl >= sx.n) sx.hl = 0;
  secRefresh();
}

static int secHit(int16_t x, int16_t y) {
  float dx = x - LCD_W / 2, dy = y - LCD_H / 2;
  if (sqrtf(dx * dx + dy * dy) < 50) return -1;
  float a = atan2f(dy, dx) * RAD_TO_DEG;
  int best = 0; float bd = 999;
  for (int k = 0; k < sx.n; k++) {
    float d = fabsf(fmodf(a - secAngle(k) + 540.0f, 360.0f) - 180.0f);
    if (d < bd) { bd = d; best = k; }
  }
  return best;
}

static void secKnob(int d) {
  sx.hl = ((sx.hl + d) % sx.n + sx.n) % sx.n;
  haptic(Buzz::Tick);
  secRefresh();
}

static void startMode(uint8_t mode) {
  if (mode != S->linkMode) { S->linkMode = mode; g_settingsDirty = true; }
  if (mode == LINK_OFF && S->seatMask) { S->seatMask = 0; g_settingsDirty = true; }
  link_begin(G, S->linkMode, S->seatMask);
  if (mode == LINK_JOIN) showJoining();
  else showSetup(0);
}

static void showStart() {
  cur = Scr::Start;
  bool haveGame = G->s.magic == Game::MAGIC;
  sx.n = 4;
  sx.it[0] = {LV_SYMBOL_PLAY, "Single dial", nullptr, 0x3E8BFF, true};
  sx.it[1] = {LV_SYMBOL_WIFI, "Multi-dial", nullptr, 0x30C37A, true};
  sx.it[2] = {LV_SYMBOL_SETTINGS, "Settings", nullptr, 0x707070, true};
  sx.it[3] = {LV_SYMBOL_LOOP, "Resume", haveGame ? PRESETS[G->s.preset].name : "no game", 0xF5A524, haveGame};
  sx.hl = S->linkMode != LINK_OFF ? 1 : 0;
  sx.kind = 0;
  secBuild(S->dialName);
}

static void showMulti() {
  cur = Scr::Multi;
  sx.n = 2;
  sx.it[0] = {LV_SYMBOL_HOME, "Host", "set up the game here", 0x30C37A, true};
  sx.it[1] = {LV_SYMBOL_WIFI, "Join", "follow another dial", 0x12B5C9, true};
  sx.hl = S->linkMode == LINK_JOIN ? 1 : 0;
  sx.kind = 1;
  secBuild("MULTI-DIAL");
}

static void showLock() {
  cur = Scr::Multi;
  sx.n = 2;
  sx.it[0] = {LV_SYMBOL_EYE_OPEN, "Open table", "any dial can join", 0x30C37A, true};
  sx.it[1] = {LV_SYMBOL_EYE_CLOSE, "Lock with PIN", "dials must enter it", 0xA970FF, true};
  sx.hl = S->hostPin[0] ? 1 : 0;
  sx.kind = 2;
  secBuild("TABLE");
}

static void secActivate(int k) {
  if (k < 0) k = sx.hl;
  sx.hl = k;
  if (!sx.it[k].enabled) { haptic(Buzz::Edge); secRefresh(); return; }
  haptic(Buzz::Press);
  if (sx.kind == 0) {
    switch (k) {
      case 0: startMode(LINK_OFF); break;
      case 1: showMulti(); break;
      case 2: mn.fromGame = false; showMenu(true); break;
      case 3: showGame(); break;
    }
  } else if (sx.kind == 1) {
    if (k == 0) showLock(); else startMode(LINK_JOIN);
  } else {
    if (k == 0) {
      S->hostPin[0] = 0; g_settingsDirty = true;
      link_set_identity(S->dialName, S->hostPin);
      startMode(LINK_HOST);
    } else {
      showKeys(KB_HOSTPIN);
    }
  }
}

// ---- join: pick a nearby table (host dial), PIN if it's locked
static struct {
  Wheel w;
  TableInfo t[6];
  int n = 0;
  lv_obj_t* msg = nullptr;
  bool built = false;
} tbl;

static void tablesItem(int i, char* out, int n) {
  if (!tbl.n) { snprintf(out, n, "Searching..."); return; }
  snprintf(out, n, "%s%s", tbl.t[i].name, tbl.t[i].locked ? "  (PIN)" : "");
}

static void joinStatus() {
  char b[48];
  uint8_t st = link_join_state();
  if (st == JS_JOINING) snprintf(b, sizeof b, "Joining %s...", link_host_name()[0] ? link_host_name() : "table");
  else if (st == JS_REJECTED) snprintf(b, sizeof b, "Wrong PIN - tap the table to retry");
  else if (!tbl.n) snprintf(b, sizeof b, "On the other dial: Multi-dial > Host");
  else snprintf(b, sizeof b, "tap a table to join");
  setText(tbl.msg, b);
  setColor(tbl.msg, st == JS_REJECTED ? C_DOWN : C_MUTED);
}

static void joinRescan() {
  TableInfo t[6];
  int n = link_tables(t, 6);
  bool changed = n != tbl.n;
  for (int i = 0; i < n && !changed; i++) changed = memcmp(t[i].mac, tbl.t[i].mac, 6) || strcmp(t[i].name, tbl.t[i].name);
  memcpy(tbl.t, t, sizeof t);
  tbl.n = n;
  if (changed) {
    tbl.w.count = n ? n : 1;
    if (tbl.w.idx >= tbl.w.count) tbl.w.idx = tbl.w.count - 1;
    wheelDraw(tbl.w);
  }
  joinStatus();
}

static void showJoining() {
  cur = Scr::Joining;
  newRoot();
  label(root, &lv_font_montserrat_14, C_ACCENT, 0, -150, "CHOOSE A TABLE");
  tbl.n = link_tables(tbl.t, 6);
  wheelBuild(tbl.w, root, tbl.n ? tbl.n : 1, tablesItem, 0);
  wheelDraw(tbl.w);
  tbl.msg = label(root, &lv_font_montserrat_14, C_MUTED, 0, 150, "");
  joinStatus();
}

static void joinTap() {
  if (!tbl.n) { haptic(Buzz::Edge); return; }
  const TableInfo& t = tbl.t[tbl.w.idx];
  haptic(Buzz::Press);
  if (t.locked) {
    memcpy(kb.joinMac, t.mac, 6);
    cpyStr(kb.joinName, t.name, NAME_LEN);
    showKeys(KB_JOINPIN);
  } else {
    link_join(t.mac, "");
    joinStatus();
  }
}

// ---------------------------------------------------------------- dimming
static uint32_t lastInputMs = 0;
static lv_obj_t* battWarn = nullptr;
static uint32_t battWarnMs = 0;
static void battWarnClose() { if (battWarn) { lv_obj_del(battWarn); battWarn = nullptr; } }
static bool dimmed = false;

void ui_apply_brightness() {
  int duty = S->brightness * 255 / 100;
  if (dimmed) duty = max(6, duty / 5);
  display_set_backlight(duty);
}

// True if this input should be swallowed because it only woke the screen.
static bool wakeInput(uint32_t now) {
  lastInputMs = now;
  if (!dimmed) return false;
  dimmed = false;
  ui_apply_brightness();
  return true;
}

// ---------------------------------------------------------------- public entry points
void ui_init(Game* g, Settings* s, bool haveGame) {
  G = g; S = s;
  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  storage_load_roster(roster);
  su.preset = S->lastPreset < PS_COUNT ? S->lastPreset : PS_CMDR;
  su.players = S->lastPlayers >= 1 && S->lastPlayers <= MAXP ? S->lastPlayers : 4;
  su.start = S->lastStart > 0 ? S->lastStart : PRESETS[su.preset].start;
  gs.view = View::Arena;
  lastInputMs = millis();
  if (haveGame) showGame(); else showStart();
}

void ui_knob(int d, uint32_t now) {
  if (wakeInput(now)) return;
  switch (cur) {
    case Scr::Setup: setupKnob(d, now); break;
    case Scr::Game: gameKnob(d, now); break;
    case Scr::Menu: if (!mn.cf) menuKnob(d); break;
    case Scr::History: if (G->s.logCount) wheelMove(hw_, d); break;
    case Scr::Names: wheelMove(nm.wheel, d); break;
    case Scr::Keys: keysHighlight(kb.hl + d); haptic(Buzz::Tick); break;
    case Scr::Seats: wheelMove(seatsW, d); break;
    case Scr::Start:
    case Scr::Multi: secKnob(d); break;
    case Scr::Joining: if (tbl.n) wheelMove(tbl.w, d); break;
  }
  lastDetentMs = now;
}

bool ui_wants_drag() {
  return (cur != Scr::Game && cur != Scr::Keys && cur != Scr::Start && cur != Scr::Multi) || dm.ov != nullptr;
}

static int arenaHit(int16_t x, int16_t y);

// Finger moving on the all-players view: draw an arrow from the starting seat to the finger.
static void gameMove(const GestEvt& e, uint32_t now) {
  if (gs.view != View::Arena || rg.ov || dm.ov || !arrowFg) return;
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

void ui_gesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::None) return;
  if (battWarn && e.g == Gest::Tap) { battWarnClose(); return; }
  if (e.g == Gest::Move) { if (cur == Scr::Game) gameMove(e, now); return; }
  if (cur == Scr::Game && arrowFg && !lv_obj_has_flag(arrowFg, LV_OBJ_FLAG_HIDDEN)) {
    arrowHide();
    refreshGame(now);
  }
  if (cur == Scr::Game && dm.ov) {
    if (e.g == Gest::Down) dmgDown(e.x, e.y, now);
    if (e.g == Gest::Up) dmgUp(now);
  }
  if (e.g == Gest::Up) return;
  if (e.g == Gest::Down) { wakeInput(now); return; }
  lastInputMs = now;
  // Finger scrolling acts exactly like turning the knob on list / value screens.
  if (e.g == Gest::Drag) { ui_knob(e.x, now); return; }
  // Tapping a row other than the highlighted one jumps to it.
  if (cur == Scr::Menu && mn.cf) {     // "are you sure?": Cancel on the left, the action on the right
    if (e.g == Gest::Tap && e.y > LCD_H / 2 + 20) {
      uint8_t id = mn.cfId;
      confirmClose();
      if (e.x > LCD_W / 2) { mn.confirm = true; menuTap(now, id); }
      else haptic(Buzz::Press);
    } else if (e.g == Gest::Long || e.g == Gest::SwipeR) { confirmClose(); haptic(Buzz::Press); }
    return;
  }
  if (e.g == Gest::Tap && cur == Scr::Menu && mn.cog && !mn.editing) {
    auto near = [&](int x) { int dx = e.x - (LCD_W / 2 + x), dy = e.y - (LCD_H / 2 + MN_TOPY); return dx * dx + dy * dy < MN_TOPR * MN_TOPR; };
    if (near(MN_TOPX)) { haptic(Buzz::Press); mn.fromGame = true; showMenu(true); return; }
    if (near(-MN_TOPX)) { menuTap(now, M_LEAVE); return; }
    if (mn.again) {
      int dx = e.x - LCD_W / 2, dy = e.y - (LCD_H / 2 + MN_AGAINY);
      if (dx * dx + dy * dy < 28 * 28) { menuTap(now, M_RESTART); return; }
    }
  }
  if (e.g == Gest::Tap) {
    Wheel* w = cur == Scr::Menu ? &mn.wheel : cur == Scr::History ? &hw_ : (cur == Scr::Setup && su.page == 0) ? &su.wheel
             : cur == Scr::Names ? &nm.wheel : cur == Scr::Seats ? &seatsW : (cur == Scr::Joining && tbl.n) ? &tbl.w : nullptr;
    int row = wheelRowAt(e.y);
    if (w && row != 0 && !(cur == Scr::Menu && mn.editing) && !(cur == Scr::History && !G->s.logCount)) {
      int target = w->idx + row;
      if (target >= 0 && target < w->count) {
        mn.confirm = false;
        wheelMove(*w, row);
        if (cur == Scr::Setup && su.page == 0) { su.preset = su.wheel.idx; su.start = PRESETS[su.preset].start; }
        if (cur == Scr::Menu) {
          uint8_t id = mn.ids[mn.wheel.idx];
          bool careful = id == M_UNDO || id == M_RESTART || id == M_NEW || id == M_LEAVE || id == M_TAKEOVER ||
                         id == M_SOLO || id == M_ADDDIAL;
          if (!careful) menuTap(now);   // settings change on the first tap
        }
      }
      return;
    }
  }
  switch (cur) {
    case Scr::Setup:
      if (e.g == Gest::Tap) { if (su.page == 3) setupTurnsTap(e.x, e.y); else setupConfirm(); }
      else if (e.g == Gest::Long || e.g == Gest::SwipeR) {
        haptic(Buzz::Long);
        if (su.page > 0) showSetup(su.page - 1);
        else if (S->linkMode == LINK_HOST) showMulti();
        else showStart();
      }
      break;
    case Scr::Game: gameGesture(e, now); break;
    case Scr::Menu:
      if (e.g == Gest::Tap) menuTap(now);
      else if (e.g == Gest::Long || e.g == Gest::SwipeR) {
        haptic(Buzz::Long);
        if (mn.settingsOnly) { if (mn.fromGame) showMenu(); else showStart(); } else showGame();
      }
      break;
    case Scr::History:
      if (e.g == Gest::Long || e.g == Gest::SwipeR || e.g == Gest::Tap) { haptic(Buzz::Long); showMenu(); }
      break;
    case Scr::Names:
      if (e.g == Gest::Tap) namesTap(now);
      else if (e.g == Gest::Long || e.g == Gest::SwipeR) { haptic(Buzz::Long); if (nm.manage) rosterBack(); else showGame(); }
      break;
    case Scr::Keys:
      if (e.g == Gest::Tap) keysTap(e.x, e.y, now);
      else if (e.g == Gest::Long || e.g == Gest::SwipeR) { haptic(Buzz::Long); keysBack(); }
      break;
    case Scr::Start:
      if (e.g == Gest::Tap) secActivate(secHit(e.x, e.y));
      else if ((e.g == Gest::Long || e.g == Gest::SwipeR) && G->s.magic == Game::MAGIC) { haptic(Buzz::Long); showGame(); }
      break;
    case Scr::Multi:
      if (e.g == Gest::Tap) secActivate(secHit(e.x, e.y));
      else if (e.g == Gest::Long || e.g == Gest::SwipeR) { haptic(Buzz::Long); if (sx.kind == 2) showMulti(); else showStart(); }
      break;
    case Scr::Joining:
      if (e.g == Gest::Tap) joinTap();
      else if (e.g == Gest::Long || e.g == Gest::SwipeR) { haptic(Buzz::Long); showMulti(); }
      break;
    case Scr::Seats:
      if (e.g == Gest::Tap) seatsTap();
      else if (e.g == Gest::Long || e.g == Gest::SwipeR) { haptic(Buzz::Long); showMenu(); }
      break;
  }
}

// Low-battery warning at 10%, 5% and 1% (on battery only): a buzz and a card over whatever is showing.
static void battCheck(uint32_t now) {
  static int warned = 101;   // lowest threshold already announced
  if (power_external()) { warned = 101; return; }
  int p = power_pct();
  if (p > warned + 3) warned = 101;   // charged back up: warn again next time
  static const int th[3] = {10, 5, 1};
  int hit = 0;
  for (int t : th) if (p <= t && t < warned) hit = t;
  if (!hit) return;
  warned = hit;
  battWarnClose();
  battWarn = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(battWarn);
  lv_obj_set_size(battWarn, 240, 120);
  lv_obj_center(battWarn);
  lv_obj_set_style_radius(battWarn, 24, 0);
  lv_obj_set_style_bg_opa(battWarn, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(battWarn, lv_color_hex(0x1A0A0A), 0);
  lv_obj_set_style_border_width(battWarn, 3, 0);
  lv_obj_set_style_border_color(battWarn, C_DOWN, 0);
  char t[32];
  snprintf(t, sizeof t, LV_SYMBOL_BATTERY_EMPTY "  Battery %d%%", p);
  label(battWarn, &lv_font_montserrat_20, C_DOWN, 0, -18, t);
  label(battWarn, &lv_font_montserrat_14, C_MUTED, 0, 16, hit == 1 ? "Charge now - about to switch off" : "Charge soon");
  label(battWarn, &lv_font_montserrat_14, C_FAINT, 0, 38, "tap to close");
  battWarnMs = now;
  haptic(Buzz::Alert);
  dimmed = false;
  lastInputMs = now;
  ui_apply_brightness();
}

void ui_tick(uint32_t now) {
  {   // the turn moved (passed here, on another dial, or rolled): select that player if this dial controls them.
      // Players can still tap other seats afterwards; that doesn't pass the turn.
    static uint8_t lastTurn = NOBODY;
    static uint16_t lastTurnNum = 0;
    if (G->s.turn != lastTurn || G->s.turnNum != lastTurnNum) {
      bool busy = cur != Scr::Game || rg.ov || dm.ov || roll.on;   // wait until the ring / damage panel closes
      if (!busy) {
        lastTurn = G->s.turn; lastTurnNum = G->s.turnNum;
        if (turnsOn() && G->s.turn != G->s.sel) {
          selectPlayer(G->s.turn);
          if (G->s.sel == G->s.turn) refreshGame(now);
        }
      }
    }
  }
  {
    static uint32_t lastBatt = 0;
    if (now - lastBatt > 5000) { lastBatt = now; battCheck(now); }
    if (battWarn && now - battWarnMs > 6000) battWarnClose();
  }
  static uint32_t lastSec = 0, lastRefresh = 0;
  if (now - lastSec >= 1000) {
    lastSec = now;
    if (G->s.magic == Game::MAGIC) {
      G->s.elapsed++;
      if (turnsOn() && !G->timerHidden() && G->turnLimit() && G->turnSecs() == G->turnLimit() * 60u) haptic(Buzz::Alert);   // time's up
    }
  }
  // Non-life edit target falls back to life after a quiet period.
  if (cur == Scr::Joining) {
    static uint32_t lastScan = 0;
    if (link_connected() && G->s.magic == Game::MAGIC) { haptic(Buzz::Long); showSeats(true); return; }
    if (now - lastScan > 500) { lastScan = now; joinRescan(); }
  }
  if (cur == Scr::Game) dmgTick(now);
  if (cur == Scr::Game && dm.ov && now - dm.touched > 15000) { closeDmg(); refreshGame(now); }
  if (cur == Scr::Game && rg.ov && now - gs.fieldTouchedMs > 8000) {
    closeRing();
    refreshGame(now);
  }
  if (hubTapMs && now - hubTapMs >= 350) {   // single tap on the hub (no second tap): pass the turn
    hubTapMs = 0;
    if (cur == Scr::Game && !rg.ov && !dm.ov && turnsOn()) { passTurn(now); refreshGame(now); }
  }
  // Cheap periodic refresh: clears pending-delta badges once the merge window passes.
  if (cur == Scr::Game && now - lastRefresh >= 100) {
    lastRefresh = now;
    refreshGame(now);
  }
  if (!dimmed && S->dimMinutes && now - lastInputMs > S->dimMinutes * 60000UL) {
    dimmed = true;
    ui_apply_brightness();
  }
}

void ui_sync(uint8_t ev, uint32_t now) {
  if (ev & LINK_STRUCTURAL) {
    if (cur == Scr::Joining) { haptic(Buzz::Long); showSeats(true); }
    else if (cur == Scr::Game || cur == Scr::Setup) showGame();
    if ((ev & LINK_ROLL) && cur == Scr::Game && gs.view == View::Arena) spinTo(link_roll_winner());
    return;
  }
  if (ev & LINK_ROLL) {   // someone rolled for first player: spin here too (or just take the result elsewhere)
    if (cur == Scr::Game && gs.view == View::Arena && !rg.ov && !dm.ov && !roll.on) spinTo(link_roll_winner());
    else if (!roll.on && link_mode() == LINK_HOST) { roll.winner = link_roll_winner(); rollSettle(now); }
  }
  if ((ev & LINK_CHANGED) && cur == Scr::Game) refreshGame(now);
}
