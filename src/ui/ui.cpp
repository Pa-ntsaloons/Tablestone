// Tablestone UI: knob-first. Rotate = change value, tap = select / act, swipe = switch player / view,
// long-press or swipe right = back. This file routes input to the current screen (each lives in its own
// ui_*.cpp) and owns the screen-wide bits: dimming and the low-battery warning.
#include "ui_internal.h"
#include "hw/display.h"
#include "hw/power.h"

bool g_settingsDirty = false;
Game* G;
Settings* S;
lv_obj_t* root = nullptr;
Scr cur = Scr::Setup;
uint32_t lastDetentMs = 0;

// ---------------------------------------------------------------- dimming
static uint32_t lastInputMs = 0;
static bool dimmed = false;

void ui_apply_brightness() {
  int duty = S->brightness * 255 / 100;
  if (dimmed) duty = max(6, duty / 5);
  display_set_backlight(duty);
}

static void wake(uint32_t now) {
  lastInputMs = now;
  if (!dimmed) return;
  dimmed = false;
  ui_apply_brightness();
}

// ---------------------------------------------------------------- low-battery warning
// At 10%, 5% and 1% (on battery only): a buzz and a card over whatever is showing.
static lv_obj_t* battWarn = nullptr;
static uint32_t battWarnMs = 0;
constexpr uint32_t BATT_CHECK_MS = 5000, BATT_WARN_MS = 6000;

static void battWarnClose() { if (battWarn) { lv_obj_del(battWarn); battWarn = nullptr; } }

static void battWarnShow(int pct, bool last, uint32_t now) {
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
  snprintf(t, sizeof t, LV_SYMBOL_BATTERY_EMPTY "  Battery %d%%", pct);
  label(battWarn, &lv_font_montserrat_20, C_DOWN, 0, -18, t);
  label(battWarn, &lv_font_montserrat_14, C_MUTED, 0, 16, last ? "Charge now - about to switch off" : "Charge soon");
  label(battWarn, &lv_font_montserrat_14, C_FAINT, 0, 38, "tap to close");
  battWarnMs = now;
  haptic(Buzz::Alert);
  dimmed = false;   // light the screen up so it's seen
  lastInputMs = now;
  ui_apply_brightness();
}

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
  battWarnShow(p, hit == 1, now);
}

// ---------------------------------------------------------------- "a dial left" heads-up
// A small pill near the bottom edge for a few seconds. It doesn't take taps: play carries on underneath.
static lv_obj_t* toast = nullptr;
static uint32_t toastMs = 0;
constexpr uint32_t TOAST_MS = 4000;

static void toastClose() { if (toast) { lv_obj_del(toast); toast = nullptr; } }

static void toastShow(const char* text, uint32_t now) {
  toastClose();
  toast = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(toast);
  lv_obj_clear_flag(toast, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(toast, LV_SIZE_CONTENT, 36);
  lv_obj_align(toast, LV_ALIGN_CENTER, 0, 122);
  lv_obj_set_style_pad_hor(toast, 16, 0);
  lv_obj_set_style_radius(toast, 18, 0);
  lv_obj_set_style_bg_opa(toast, LV_OPA_90, 0);
  lv_obj_set_style_bg_color(toast, lv_color_hex(0x1C1C1C), 0);
  lv_obj_set_style_border_width(toast, 2, 0);
  lv_obj_set_style_border_color(toast, lv_color_hex(0xE0A030), 0);
  lv_obj_t* l = lv_label_create(toast);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(l, C_TXT, 0);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  toastMs = now;
  haptic(Buzz::Press);
  wake(now);
}

static void leftCheck(uint32_t now) {
  if (toast && now - toastMs < TOAST_MS) return;   // one at a time
  toastClose();
  char name[NAME_LEN], t[48];
  bool bye;
  if (!link_take_left(name, sizeof name, &bye)) return;
  snprintf(t, sizeof t, bye ? "%s left the table" : "%s disconnected", name);
  toastShow(t, now);
}

// ---------------------------------------------------------------- public entry points
void ui_init(Game* g, Settings* s, bool haveGame) {
  G = g; S = s;
  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  storage_load_roster(roster);
  link_set_roster(&roster);
  setupInit();
  gv.view = View::Arena;
  lastInputMs = millis();
  showStart(haveGame);   // after power-up always land on home; Resume picks the saved game back up
}

void ui_knob(int d, uint32_t now) {
  bool wasDimmed = dimmed;
  wake(now);
  if (wasDimmed) return;   // this turn only woke the screen
  switch (cur) {
    case Scr::Setup: setupKnob(d, now); break;
    case Scr::Game: gameKnob(d, now); break;
    case Scr::Menu: menuKnob(d); break;
    case Scr::History: historyKnob(d); break;
    case Scr::Names: namesKnob(d); break;
    case Scr::Keys: keysKnob(d); break;
    case Scr::Seats: seatsKnob(d); break;
    case Scr::Wait: break;
    case Scr::Dice: diceKnob(d); break;
    case Scr::Start:
    case Scr::Multi: homeKnob(d); break;
    case Scr::Joining: joinKnob(d); break;
  }
  lastDetentMs = now;
}

bool ui_wants_drag() {
  return (cur != Scr::Game && cur != Scr::Keys && cur != Scr::Start && cur != Scr::Multi &&
          cur != Scr::Dice) || damageOpen();
}

void ui_gesture(const GestEvt& in, uint32_t now) {
  GestEvt e = in;
  if (e.g == Gest::Tap && backHit(e.x, e.y)) e.g = Gest::SwipeR;   // the back arrow: same as swiping back
  if (e.g == Gest::None) return;
  if (battWarn && e.g == Gest::Tap) { battWarnClose(); return; }
  if (cur == Scr::Game) gamePointer(e, now);   // drag arrow, damage-panel tooltips
  if (e.g == Gest::Move || e.g == Gest::Up) return;
  if (e.g == Gest::Down) { wake(now); return; }
  lastInputMs = now;
  // Finger scrolling acts exactly like turning the knob on list / value screens.
  if (e.g == Gest::Drag) { ui_knob(e.x, now); return; }
  switch (cur) {
    case Scr::Setup: setupGesture(e, now); break;
    case Scr::Game: gameGesture(e, now); break;
    case Scr::Menu: menuGesture(e, now); break;
    case Scr::History: historyGesture(e, now); break;
    case Scr::Names: namesGesture(e, now); break;
    case Scr::Keys: keysGesture(e, now); break;
    case Scr::Start:
    case Scr::Multi: homeGesture(e, now); break;
    case Scr::Joining: joinGesture(e, now); break;
    case Scr::Seats: seatsGesture(e, now); break;
    case Scr::Wait: waitGesture(e, now); break;
    case Scr::Dice: diceGesture(e, now); break;
  }
}

void ui_tick(uint32_t now) {
  gameFollowTurn(now);
  static uint32_t lastBatt = 0, lastSec = 0;
  if (now - lastBatt > BATT_CHECK_MS) { lastBatt = now; battCheck(now); }
  if (battWarn && now - battWarnMs > BATT_WARN_MS) battWarnClose();
  leftCheck(now);
  if (now - lastSec >= 1000) {   // game clock
    lastSec = now;
    if (G->s.magic == Game::MAGIC) {
      G->s.elapsed++;
      if (turnsOn() && !G->timerHidden() && G->turnLimit() && G->turnSecs() == G->turnLimit() * 60u) haptic(Buzz::Alert);   // time's up
    }
  }
  if (cur == Scr::Joining && joinTick(now)) return;
  // Host: joined dials wait while a new game is being set up here.
  if (link_mode() == LINK_HOST)
    link_set_busy(cur == Scr::Setup || (namingForSetup() && (cur == Scr::Names || cur == Scr::Keys)));
  // Joined dial: wait for the host's new game; back to the game if it changed its mind.
  if (link_mode() == LINK_JOIN) {
    // Still choosing players / names: the host holds the roll for first player until every dial is done.
    link_set_busy(cur == Scr::Wait || seatsBeforeGame() || (namingForJoin() && (cur == Scr::Names || cur == Scr::Keys)));
    if (link_host_busy() && cur == Scr::Game && !ringOpen() && !damageOpen()) showWaiting();
    else if (cur == Scr::Wait && !link_host_busy()) showGame();   // the host went back to the game
  }
  gameTick(now);
  if (cur == Scr::Dice) diceTick(now);
  if (!dimmed && S->dimMinutes && now - lastInputMs > S->dimMinutes * 60000UL) {
    dimmed = true;
    ui_apply_brightness();
  }
}

void ui_sync(uint8_t ev, uint32_t now) {
  if (ev & LINK_SEAT) {   // the host gave this dial its players
    S->seatMask = link_seat();
    g_settingsDirty = true;
    if (!mine(G->s.sel) && firstMine() >= 0) G->s.sel = firstMine();
    if (cur == Scr::Game) showGame();
  }
  gameSync(ev, now);
}
