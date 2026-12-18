// Quick start: choose the game, the number of players, who's playing, starting life, and whether to track turns.
#include "ui_internal.h"

LV_IMG_DECLARE(logo_magic);
LV_IMG_DECLARE(logo_lorcana);

enum { PG_GAME, PG_PLAYERS, PG_WHO, PG_START, PG_TURNS, PG_COUNT };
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
} su;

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
  static const char* titles[PG_COUNT] = {"CHOOSE GAME", "PLAYERS", "WHO'S PLAYING", "STARTING", "TURNS"};
  char t[32];
  if (page == PG_START) snprintf(t, sizeof t, "STARTING %s", PRESETS[su.preset].mainLabel);
  else snprintf(t, sizeof t, "%s", titles[page]);
  label(root, &lv_font_montserrat_20, C_ACCENT, 0, -148, t);
  if (page == PG_GAME) {
    wheelBuild(su.wheel, root, PS_COUNT, presetItem, su.preset);
    wheelSetIcons(su.wheel, root, presetIcon);
    wheelDraw(su.wheel);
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
}

void setupKnob(int d, uint32_t now) {
  if (su.page == PG_TURNS) { haptic(Buzz::Edge); return; }
  if (su.page == PG_GAME) {
    if (wheelMove(su.wheel, d)) pickPreset();
    return;
  }
  if (su.page == PG_WHO) { wheelMove(su.wheel, d); return; }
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
    if (su.who == WHO_PICK) { showNamesForSetup(-1, su.players, su.names); return; }   // name the seats now
    if (su.who >= WHO_GROUP) { showNamesForSetup(su.who - WHO_GROUP, su.players, su.names); return; }
  }
  if (su.page < PG_TURNS) { showSetup(su.page + 1); return; }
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
  if (link_mode() == LINK_HOST) showSeats(true);   // host: pick this dial's players first
  else showGame();
}

void setupGesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Tap) {
    if (su.page == PG_GAME && wheelTapRow(su.wheel, e.y)) {
      if (su.wheel.idx != su.preset) pickPreset();   // only when the tap actually moved the list
      return;
    }
    if (su.page == PG_WHO && wheelTapRow(su.wheel, e.y)) return;
    if (su.page == PG_TURNS) setupTurnsTap(e.y); else setupConfirm();
  } else if (isBack(e)) {
    haptic(Buzz::Long);
    if (su.page > 0) showSetup(su.page - 1);
    else if (S->linkMode == LINK_HOST) showMulti();
    else showStart();
  }
}
