// Home screen and the multi-dial choices: big tappable sections around a small centre. Then joining a table.
#include "ui_internal.h"
#include "hw/power.h"

struct Sec { const char* icon; const char* title; const char* sub; uint32_t color; bool enabled; };
enum SecKind : uint8_t { SEC_HOME, SEC_MULTI, SEC_LOCK };

static struct {
  Sec it[5];
  int n = 0, hl = 0;
  uint8_t kind = SEC_HOME;
  lv_obj_t* arcs[5];
} sx;

static float secAngle(int k) { return sx.n == 2 ? (k == 0 ? 270.0f : 90.0f) : 270.0f + k * 360.0f / sx.n; }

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
  // Centre: the dial's name (or the page's title) and the battery.
  lv_obj_t* hub = roundBtn(root, 0, 0, 96, lv_color_hex(0x0C0C0C));
  label(hub, &lv_font_montserrat_14, C_ACCENT, 0, -8, hubText);
  char bt[24];
  battText(bt, sizeof bt);
  label(hub, &lv_font_montserrat_14, (!power_external() && power_pct() <= 10) ? C_DOWN : C_MUTED, 0, 14, bt);
  if (sx.hl >= sx.n) sx.hl = 0;
  secRefresh();
}

static int secHit(int16_t x, int16_t y) {
  if (touchDist(x, y) < 50) return -1;
  return nearestAngle(touchAngle(x, y), sx.n, secAngle);
}

void startMode(uint8_t mode) {
  // Already hosting (New game... > Host): keep the table up, so the joined dials stay with us.
  if (mode == LINK_HOST && link_mode() == LINK_HOST && S->linkMode == LINK_HOST) { showSetup(0); return; }
  if (mode != S->linkMode) { S->linkMode = mode; g_settingsDirty = true; }
  if (mode == LINK_OFF && S->seatMask) { S->seatMask = 0; g_settingsDirty = true; }
  link_begin(G, S->linkMode, S->seatMask);
  if (mode == LINK_JOIN) showJoining();
  else showSetup(0);
}

void showStart(bool resumeHl) {
  cur = Scr::Start;
  bool haveGame = G->s.magic == Game::MAGIC;
  sx.n = 5;
  sx.it[0] = {LV_SYMBOL_PLAY, "Single dial", nullptr, 0x3E8BFF, true};
  sx.it[1] = {LV_SYMBOL_WIFI, "Multi-dial", nullptr, 0x30C37A, true};
  sx.it[2] = {LV_SYMBOL_SETTINGS, "Settings", nullptr, 0x707070, true};
  sx.it[3] = {LV_SYMBOL_LOOP, "Resume", haveGame ? PRESETS[G->s.preset].name : "no game", 0xF5A524, haveGame};
  sx.it[4] = {LV_SYMBOL_SHUFFLE, "Dice", nullptr, 0xA970FF, true};
  sx.hl = (resumeHl && haveGame) ? 3 : S->linkMode != LINK_OFF ? 1 : 0;
  sx.kind = SEC_HOME;
  secBuild(S->dialName);
}

void showMulti() {
  cur = Scr::Multi;
  sx.n = 2;
  sx.it[0] = {LV_SYMBOL_HOME, "Host", "set up the game here", 0x30C37A, true};
  sx.it[1] = {LV_SYMBOL_WIFI, "Join", "follow another dial", 0x12B5C9, true};
  sx.hl = S->linkMode == LINK_JOIN ? 1 : 0;
  sx.kind = SEC_MULTI;
  secBuild("MULTI-DIAL");
  backBtn();
}

void showLock() {
  cur = Scr::Multi;
  sx.n = 2;
  sx.it[0] = {LV_SYMBOL_EYE_OPEN, "Open table", "any dial can join", 0x30C37A, true};
  sx.it[1] = {LV_SYMBOL_EYE_CLOSE, "Lock with PIN", "dials must enter it", 0xA970FF, true};
  sx.hl = S->hostPin[0] ? 1 : 0;
  sx.kind = SEC_LOCK;
  secBuild("TABLE");
  backBtn();
}

// Tap a section, or tap the centre for the highlighted one (k < 0).
static void secActivate(int k) {
  if (k < 0) k = sx.hl;
  sx.hl = k;
  if (!sx.it[k].enabled) { haptic(Buzz::Edge); secRefresh(); return; }
  haptic(Buzz::Press);
  switch (sx.kind) {
    case SEC_HOME:
      switch (k) {
        case 0: startMode(LINK_OFF); break;
        case 1: showMulti(); break;
        case 2: showSettings(false); break;
        case 3: showGame(); break;
        case 4: showDice(false); break;
      }
      break;
    case SEC_MULTI:
      if (k == 0) showLock(); else startMode(LINK_JOIN);
      break;
    default:
      if (k == 0) {
        S->hostPin[0] = 0; g_settingsDirty = true;
        link_set_identity(S->dialName, S->hostPin);
        startMode(LINK_HOST);
      } else {
        showKeys(KB_HOSTPIN);
      }
      break;
  }
}

void homeKnob(int d) {
  sx.hl = ((sx.hl + d) % sx.n + sx.n) % sx.n;
  haptic(Buzz::Tick);
  secRefresh();
}

void homeGesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Tap) { secActivate(secHit(e.x, e.y)); return; }
  if (!isBack(e)) return;
  if (cur == Scr::Start) {
    if (G->s.magic == Game::MAGIC) { haptic(Buzz::Long); showGame(); }
  } else {
    haptic(Buzz::Long);
    if (sx.kind == SEC_LOCK) showMulti(); else showStart();
  }
}

// ---------------------------------------------------------------- join: pick a nearby table, PIN if it's locked
constexpr int MAX_TABLES = 6;
static struct {
  Wheel w;
  TableInfo t[MAX_TABLES];
  int n = 0;
  lv_obj_t* msg = nullptr;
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
  TableInfo t[MAX_TABLES];
  int n = link_tables(t, MAX_TABLES);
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

void showJoining() {
  cur = Scr::Joining;
  newRoot();
  label(root, &lv_font_montserrat_14, C_ACCENT, 0, -150, "CHOOSE A TABLE");
  tbl.n = link_tables(tbl.t, MAX_TABLES);
  wheelBuild(tbl.w, root, tbl.n ? tbl.n : 1, tablesItem, 0);
  wheelDraw(tbl.w);
  tbl.msg = label(root, &lv_font_montserrat_14, C_MUTED, 0, 150, "");
  joinStatus();
  backBtn();
}

static void joinTap() {
  if (!tbl.n) { haptic(Buzz::Edge); return; }
  const TableInfo& t = tbl.t[tbl.w.idx];
  haptic(Buzz::Press);
  if (t.locked) showJoinPin(t.mac, t.name);
  else {
    link_join(t.mac, "");
    joinStatus();
  }
}

void joinKnob(int d) { if (tbl.n) wheelMove(tbl.w, d); }

// ---------------------------------------------------------------- waiting for the host's new game
void showWaiting() {
  cur = Scr::Wait;
  newRoot();
  char t[48];
  snprintf(t, sizeof t, "%s", link_host_name()[0] ? link_host_name() : "The host");
  label(root, &lv_font_montserrat_20, C_ACCENT, 0, -40, t);
  label(root, &lv_font_montserrat_20, C_TXT, 0, -10, "is setting up a new game");
  label(root, &lv_font_montserrat_14, C_MUTED, 0, 30, "you'll name your players when it starts");
  label(root, &lv_font_montserrat_14, C_FAINT, 0, 120, "back arrow or hold for menu");
  backBtn();
}

bool joinedHasSeats() {   // "All players" (0) counts: a shared dial
  return !S->seatMask || (S->seatMask & ((1 << G->s.nPlayers) - 1));
}

// New game from the host: name this dial's players. Joining one already going: straight in. Only a dial with
// no players in this game asks which it runs.
void joinedEnterGame(bool newGame) {
  if (!joinedHasSeats()) { haptic(Buzz::Long); showSeats(true); }
  else if (newGame && S->seatMask) showNamesForJoin();
  else showGame();
}

void waitGesture(const GestEvt& e, uint32_t now) {
  if (isBack(e)) { haptic(Buzz::Long); showMenu(); }
}

void joinGesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Tap && tbl.n && wheelTapRow(tbl.w, e.y)) return;
  if (e.g == Gest::Tap) joinTap();
  else if (isBack(e)) { haptic(Buzz::Long); showMulti(); }
}

bool joinTick(uint32_t now) {
  static uint32_t lastScan = 0;
  if (link_connected() && G->s.magic == Game::MAGIC) {
    haptic(Buzz::Long);
    if (link_host_busy()) showWaiting();   // the host is setting up: it decides who runs which players
    else joinedEnterGame(false);
    return true;
  }
  if (now - lastScan > 500) { lastScan = now; joinRescan(); }
  return false;
}
