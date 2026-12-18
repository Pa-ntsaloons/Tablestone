// Quick start: choose the game, the number of players, which dial runs which players (when dials have joined),
// who's playing, starting life, and whether to track turns.
#include "ui_internal.h"

LV_IMG_DECLARE(logo_magic);
LV_IMG_DECLARE(logo_lorcana);
LV_IMG_DECLARE(logo_yugioh);
LV_IMG_DECLARE(logo_rift);
LV_IMG_DECLARE(logo_fab);
LV_IMG_DECLARE(logo_swu);
LV_IMG_DECLARE(logo_sorcery);
LV_IMG_DECLARE(logo_pal);
LV_IMG_DECLARE(logo_onepiece);
LV_IMG_DECLARE(logo_custom);

enum { PG_GAME, PG_PLAYERS, PG_DIALS, PG_WHO, PG_START, PG_TURNS, PG_COUNT };
constexpr int MAXDIALS = 1 + 8;   // this dial + joined dials
// Who's playing: just numbers, last game's names, a playgroup (WHO_GROUP + g), or name each seat after Start.
enum : int { WHO_NUMBERS = 0, WHO_SAME = 1, WHO_PICK = 2, WHO_GROUP = 16 };

static struct {
  int page = 0;
  uint8_t preset = PS_CMDR, players = 4;
  bool track = false, timer = true;   // turns page check boxes (timer is greyed out while track is off)
  int16_t start = 40;
  int who = WHO_NUMBERS;   // who's playing page: a WhoRow
  char names[MAXP][PNAME_LEN];   // chosen on the who's playing page; given to the game at Start
  Wheel wheel;
  lv_obj_t* big = nullptr;
  // Dials page: this dial (0) and the joined dials, how many players each runs (seats in order, this dial first).
  int nDials;
  uint8_t slot[MAXDIALS];   // [k >= 1]: the joined dial's link slot
  uint8_t count[MAXDIALS];
  bool editing;             // turning the knob changes the highlighted dial's count
  bool planned;             // the dials page decided who runs which players for this game
  uint8_t myMask;           // ...and these are this dial's
} su;

// The dials page shows when other dials have joined and there are enough players to go round.
static bool dialsPage() {
  uint8_t sl[MAXDIALS];
  int n = link_dials(sl, MAXDIALS - 1);
  return link_mode() == LINK_HOST && n > 0 && su.players >= n + 1;
}

static void dialsBuild() {
  su.nDials = 1 + link_dials(su.slot + 1, MAXDIALS - 1);
  int base = su.players / su.nDials, extra = su.players % su.nDials;   // even split, the first dials get any extra
  for (int k = 0; k < su.nDials; k++) su.count[k] = base + (k < extra ? 1 : 0);
  su.editing = false;
}

static int dialFirst(int k) {
  int f = 0;
  for (int j = 0; j < k; j++) f += su.count[j];
  return f;
}

static void dialsItem(int i, char* out, int n) {
  if (i >= su.nDials) { snprintf(out, n, "Next"); return; }
  const char* name = i == 0 ? S->dialName : link_dial_name(su.slot[i]);
  int f = dialFirst(i) + 1, c = su.count[i];
  if (c == 1) snprintf(out, n, "%s: 1 (P%d)", name, f);
  else snprintf(out, n, "%s: %d (P%d-P%d)", name, c, f, f + c - 1);
}

// Change one dial's count; another dial gives up or takes the difference (this dial, or the last one).
static void dialsAdjust(int k, int d) {
  int nc = su.count[k] + d;
  if (nc < 1 || nc > su.players - (su.nDials - 1)) { haptic(Buzz::Edge); return; }
  int other = -1;
  if (d > 0) {
    if (k != 0 && su.count[0] > 1) other = 0;
    else for (int j = su.nDials - 1; j >= 0; j--) if (j != k && su.count[j] > 1) { other = j; break; }
  } else other = k != 0 ? 0 : su.nDials - 1;
  if (other < 0) { haptic(Buzz::Edge); return; }
  su.count[k] = nc;
  su.count[other] -= d;
  haptic(Buzz::Tick);
  wheelDraw(su.wheel);
}

// Leaving the dials page: this dial takes its players now, the joined dials are sent theirs.
static void dialsApply() {
  for (int k = 0; k < su.nDials; k++) {
    int f = dialFirst(k);
    uint8_t m = (uint8_t)(((1 << su.count[k]) - 1) << f);
    if (k == 0) su.myMask = m; else link_assign_seats(su.slot[k], m);
  }
  S->seatMask = su.myMask;
  g_settingsDirty = true;
  link_set_seat(su.myMask);
  su.planned = true;
}

void setupInit() {
  su.preset = S->lastPreset < PS_COUNT ? S->lastPreset : PS_CMDR;
  su.players = S->lastPlayers >= 1 && S->lastPlayers <= MAXP ? S->lastPlayers : 4;
  su.start = S->lastStart > 0 ? S->lastStart : PRESETS[su.preset].start;
}

static void presetItem(int i, char* out, int n) { snprintf(out, n, "%s", PRESETS[i].name); }

static const lv_img_dsc_t* presetIcon(int i, uint32_t* tint) {
  switch (i) {
    case PS_MTG20: case PS_CMDR: *tint = 0xF06A1E; return &logo_magic;
    case PS_LORCANA: *tint = 0xE8C878; return &logo_lorcana;
    case PS_YGO: *tint = 0xF59A30; return &logo_yugioh;
    case PS_RIFT: *tint = 0xE2702A; return &logo_rift;
    case PS_FAB: *tint = 0xD8283C; return &logo_fab;
    case PS_SWU: *tint = 0xC8C8C8; return &logo_swu;
    case PS_SORCERY: *tint = 0x3E8BFF; return &logo_sorcery;
    case PS_PAL: *tint = 0xD9B878; return &logo_pal;
    case PS_OP: *tint = 0x2EB5B0; return &logo_onepiece;
    case PS_CUSTOM: *tint = 0xB0B0B0; return &logo_custom;
    default: return nullptr;
  }
}

static void pickPreset() {
  su.preset = su.wheel.idx;
  su.start = PRESETS[su.preset].start;
}

// ---- who's playing page
static int whoRows[3 + GROUPS_N], whoN;

static bool lastHadNames() {
  for (int i = 0; i < MAXP; i++) if (G->s.magic == Game::MAGIC && G->s.p[i].name[0]) return true;
  return false;
}

static int groupMembers(int g) {
  int n = 0;
  for (int i = 0; i < roster.count; i++) n += (roster.groups[i] >> g) & 1;
  return n;
}

static void whoBuild() {
  whoN = 0;
  whoRows[whoN++] = WHO_NUMBERS;
  if (lastHadNames()) whoRows[whoN++] = WHO_SAME;
  for (int g = 0; g < roster.groupCount; g++) if (groupMembers(g)) whoRows[whoN++] = WHO_GROUP + g;
  whoRows[whoN++] = WHO_PICK;
}

static void whoItem(int i, char* out, int n) {
  int w = whoRows[i];
  if (w == WHO_NUMBERS) {
    if (su.players > 1) snprintf(out, n, "Player 1-%d", su.players); else snprintf(out, n, "Player 1");
  } else if (w == WHO_SAME) snprintf(out, n, "Same as last game");
  else if (w == WHO_PICK) snprintf(out, n, "Choose names...");
  else snprintf(out, n, LV_SYMBOL_DIRECTORY " %s (%d)", roster.groupNames[w - WHO_GROUP], groupMembers(w - WHO_GROUP));
}

// Names for the new game's seats (the game keeps the last game's names unless told otherwise).
static void whoApply() {
  if (su.who == WHO_SAME) return;
  for (int i = 0; i < MAXP; i++) G->setName(i, i < su.players ? su.names[i] : "");
}

void setupNamesDone() { showSetup(PG_START); }
void setupNamesBack() { showSetup(PG_WHO); }

// ---- turns page: two check boxes and a Start button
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

static void setupConfirm();

// Tap on the turns page: toggle a box, or Start the game.
static void setupTurnsTap(int16_t y) {
  int dy = y - LCD_H / 2;
  bool can = su.players > 1;
  if (dy > SU_STARTY - 32 && dy < SU_STARTY + 32) { setupConfirm(); return; }
  if (can && dy > SU_TRACKY - 26 && dy < SU_TRACKY + 26) { su.track = !su.track; haptic(Buzz::Press); showSetup(PG_TURNS); return; }
  if (dy > SU_TIMERY - 26 && dy < SU_TIMERY + 26) {
    if (!(can && su.track)) { haptic(Buzz::Edge); return; }
    su.timer = !su.timer; haptic(Buzz::Press); showSetup(PG_TURNS); return;
  }
}

// ---- pages
static void pageDots(int page) {
  for (int i = 0; i < PG_COUNT; i++) {
    lv_obj_t* d = box(root);
    lv_obj_set_size(d, 10, 10);
    lv_obj_set_style_radius(d, 5, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(d, i == page ? C_TXT : C_FAINT, 0);
    lv_obj_align(d, LV_ALIGN_CENTER, i * 22 - (PG_COUNT - 1) * 11, 150);
  }
}

static void setupBigRefresh() {
  char b[16];
  int v = su.page == PG_PLAYERS ? su.players : su.start;
  snprintf(b, sizeof b, "%d", v);
  setFont(su.big, numFont(v, true));
  setText(su.big, b);
}

void showSetup(int page) {
  cur = Scr::Setup;
  su.page = page;
  newRoot();
  static const char* titles[PG_COUNT] = {"CHOOSE GAME", "PLAYERS", "DIALS", "WHO'S PLAYING", "STARTING", "TURNS"};
  if (page <= PG_DIALS) su.planned = false;   // (re)deciding who runs which players
  char t[32];
  if (page == PG_START) snprintf(t, sizeof t, "STARTING %s", PRESETS[su.preset].mainLabel);
  else snprintf(t, sizeof t, "%s", titles[page]);
  label(root, &lv_font_montserrat_20, C_ACCENT, 0, -148, t);
  if (page == PG_GAME) {
    wheelBuild(su.wheel, root, PS_COUNT, presetItem, su.preset);
    wheelSetIcons(su.wheel, root, presetIcon);
    wheelDraw(su.wheel);
  } else if (page == PG_DIALS) {
    dialsBuild();
    wheelBuild(su.wheel, root, su.nDials + 1, dialsItem, 0);
    wheelDraw(su.wheel);
    label(root, &lv_font_montserrat_14, C_MUTED, 0, -126, "players on each: tap, then turn");
  } else if (page == PG_WHO) {
    whoBuild();
    int focus = 0;
    for (int i = 0; i < whoN; i++) if (whoRows[i] == su.who) focus = i;
    wheelBuild(su.wheel, root, whoN, whoItem, focus);
    wheelDraw(su.wheel);
  } else if (page == PG_TURNS) {
    setupTurnsDraw();
  } else {
    su.big = label(root, &font_num120, C_TXT, 0, -4, "");
    label(root, &lv_font_montserrat_14, C_MUTED, 0, 92, "turn to set  -  tap for next");
    setupBigRefresh();
  }
  pageDots(page);
  backBtn();
}

void setupKnob(int d, uint32_t now) {
  if (su.page == PG_TURNS) { haptic(Buzz::Edge); return; }
  if (su.page == PG_GAME) {
    if (wheelMove(su.wheel, d)) pickPreset();
    return;
  }
  if (su.page == PG_WHO) { wheelMove(su.wheel, d); return; }
  if (su.page == PG_DIALS) {
    if (su.editing) dialsAdjust(su.wheel.idx, d); else wheelMove(su.wheel, d);
    return;
  }
  if (su.page == PG_PLAYERS) {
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
  if (su.page == PG_WHO) {
    su.who = whoRows[su.wheel.idx];
    memset(su.names, 0, sizeof su.names);
    uint8_t own = su.planned ? su.myMask : 0;   // with dials: only this dial's players (the others name theirs)
    if (su.who == WHO_PICK) { showNamesForSetup(-1, su.players, su.names, own); return; }   // name the seats now
    if (su.who >= WHO_GROUP) { showNamesForSetup(su.who - WHO_GROUP, su.players, su.names, own); return; }
  }
  if (su.page == PG_DIALS) {
    if (su.wheel.idx < su.nDials) {   // a dial: start / stop changing its count with the knob
      su.editing = !su.editing;
      wheelSetEditing(su.wheel, su.editing);
      return;
    }
    dialsApply();
  }
  if (su.page < PG_TURNS) { showSetup(su.page + 1 == PG_DIALS && !dialsPage() ? PG_WHO : su.page + 1); return; }
  G->newGame(su.preset, su.players, su.start);
  whoApply();
  G->s.timerCfg = su.timer ? 0 : 0x80;
  setPendingRoll(su.track && su.players > 1);
  link_new_game();
  S->lastPreset = su.preset; S->lastPlayers = su.players; S->lastStart = su.start;
  g_settingsDirty = true;
  setupFinish();
}

// After a new game is set up (and its seats named, if chosen).
void setupFinish() {
  bool planned = su.planned;
  su.planned = false;
  if (link_mode() == LINK_HOST && !planned) showSeats(true);   // host: pick this dial's players first
  else showGame();
}

void setupGesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Tap) {
    if (su.page == PG_GAME && wheelTapRow(su.wheel, e.y)) {
      if (su.wheel.idx != su.preset) pickPreset();   // only when the tap actually moved the list
      return;
    }
    if (su.page == PG_WHO && wheelTapRow(su.wheel, e.y)) return;
    if (su.page == PG_DIALS && !su.editing && wheelTapRow(su.wheel, e.y)) return;
    if (su.page == PG_TURNS) setupTurnsTap(e.y); else setupConfirm();
  } else if (isBack(e)) {
    haptic(Buzz::Long);
    if (su.page == PG_DIALS && su.editing) { su.editing = false; wheelSetEditing(su.wheel, false); return; }
    if (su.page > 0) showSetup(su.page - 1 == PG_DIALS && !dialsPage() ? PG_PLAYERS : su.page - 1);
    else if (S->linkMode == LINK_HOST) showMulti();
    else showStart();
  }
}
