// The in-game menu (☰), the dial's own settings (⚙), "are you sure?" confirmations, and the history list.
#include "ui_internal.h"
#include "hw/power.h"

enum MenuId : uint8_t { M_BACK, M_VIEW, M_UNDO, M_HISTORY, M_MONARCH, M_DAYNIGHT, M_RESTART, M_NEW, M_BRIGHT, M_HAPTIC,
                        M_FACE, M_DIM, M_BATT, M_LINK, M_SEAT, M_LEAVE, M_DIALNAME, M_PIN, M_SETTINGS, M_ADDDIAL,
                        M_TAKEOVER, M_SOLO, M_FINDTABLE, M_NAMES, M_ROLL, M_PASS, M_ENDTURNS, M_TURNLIMIT, M_TIMER, M_DICE };

static struct {
  Wheel wheel;
  uint8_t ids[16];
  int n = 0;
  bool editing = false;        // brightness: the knob changes the value instead of moving the list
  bool confirm = false;        // set only by the "are you sure?" screen
  bool settingsOnly = false;
  bool fromGame = false;       // settings opened from the in-game menu: Back returns there (else home)
  lv_obj_t* cog = nullptr;
  lv_obj_t* leave = nullptr;
  lv_obj_t* again = nullptr;
  lv_obj_t* cf = nullptr;      // "are you sure?" overlay
  uint8_t cfId = 0;            // ...and what it is asking about
} mn;

static const char* HAPTIC_NAMES[4] = {"Off", "Light", "Medium", "Strong"};
static const uint8_t DIM_STEPS[] = {0, 1, 2, 5, 10, 30};
static const uint8_t TURN_LIMITS[] = {0, 1, 2, 3, 5, 10};

// Top row of the in-game menu: leave (left), play again (middle), settings (right).
constexpr int MN_TOPX = 100, MN_TOPY = -118, MN_TOPR = 34, MN_AGAINY = -140, MN_AGAINR = 28;

// Taking these needs a deliberate tap on the highlighted row (or a confirmation), never a tap on a
// neighbouring row that just scrolls to it.
static bool careful(uint8_t id) {
  return id == M_UNDO || id == M_RESTART || id == M_NEW || id == M_LEAVE || id == M_TAKEOVER || id == M_SOLO ||
         id == M_ADDDIAL;
}

static void menuItem(int i, char* out, int n) {
  char f[24];
  switch (mn.ids[i]) {
    case M_BACK: snprintf(out, n, mn.settingsOnly ? "Back" : "Back to game"); break;
    case M_SETTINGS: snprintf(out, n, LV_SYMBOL_SETTINGS "  Dial settings"); break;
    case M_VIEW: snprintf(out, n, gv.view == View::Arena ? "Single-player view" : "All-players view"); break;
    case M_UNDO: {
      const Event* e = G->lastEvent();
      if (!e) { snprintf(out, n, "Undo  (empty)"); break; }
      G->fieldName(e->field, f, sizeof f);
      if (e->field == F_MONARCH || e->field == F_DAYNIGHT) { snprintf(out, n, "Undo  %s", f); break; }
      snprintf(out, n, e->delta > 0 ? "Undo  P%d %s +%d" : "Undo  P%d %s %d", e->player + 1, f, e->delta);
      break;
    }
    case M_HISTORY: snprintf(out, n, "History (%d)", G->s.logCount); break;
    case M_DICE: snprintf(out, n, "Roll dice"); break;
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

// ---------------------------------------------------------------- "are you sure?"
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
  mn.cf = overlay(0, lv_color_black());
  label(mn.cf, &lv_font_montserrat_20, C_TXT, 0, -62, t);
  lv_obj_t* l = label(mn.cf, &lv_font_montserrat_14, C_MUTED, 0, -12, m);
  lv_obj_set_width(l, 250);
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  for (int k = 0; k < 2; k++) {   // Cancel on the left, the action on the right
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

// ---------------------------------------------------------------- screen
void showMenu(bool settingsOnly) {
  cur = Scr::Menu;
  newRoot();
  mn.n = 0; mn.editing = false; mn.confirm = false;
  mn.settingsOnly = settingsOnly;
  mn.cog = mn.leave = mn.cf = mn.again = nullptr;
  auto add = [](uint8_t id) { mn.ids[mn.n++] = id; };
  add(M_BACK);
  if (settingsOnly) {
    add(M_NAMES); add(M_DIALNAME); add(M_PIN); add(M_BRIGHT); add(M_HAPTIC); add(M_FACE); add(M_DIM); add(M_BATT);
    label(root, &lv_font_montserrat_14, C_ACCENT, 0, -150, "SETTINGS");
    wheelBuild(mn.wheel, root, mn.n, menuItem, 1);
    wheelDraw(mn.wheel);
    backBtn();
    return;
  }
  bool multi = G->s.nPlayers > 1, turns = G->s.turn != NOBODY;
  uint8_t lm = link_mode();
  if (multi) add(M_VIEW);
  add(M_UNDO);
  add(M_HISTORY);
  add(M_DICE);
  if (multi) {
    if (turns) add(M_PASS);
    add(M_ROLL);
    if (turns) {
      add(M_TIMER);
      if (!G->timerHidden()) add(M_TURNLIMIT);
      add(M_ENDTURNS);
    }
  }
  if (G->preset().flags & PF_MONARCH) add(M_DAYNIGHT);   // monarch lives in each player's ring
  if (lm != LINK_JOIN) { add(M_RESTART); add(M_NEW); }   // joined dials follow the host's game
  // Dials can come and go mid-game: share this game, hand hosting over, or keep it here alone.
  add(lm == LINK_OFF ? M_ADDDIAL : M_LINK);
  if (lm == LINK_JOIN && !link_connected()) add(M_FINDTABLE);
  if (lm == LINK_JOIN) add(M_TAKEOVER);
  if (lm != LINK_OFF) add(M_SOLO);
  if (lm == LINK_JOIN) add(M_LEAVE);
  if (lm != LINK_OFF) add(M_SEAT);
  add(M_SETTINGS);
  // Play again sits in the middle of the top row (not on joined dials: the host restarts).
  if (lm != LINK_JOIN) mn.again = roundBtn(root, 0, MN_AGAINY, 42, lv_color_hex(0x1F5130), LV_SYMBOL_REFRESH);
  else label(root, &lv_font_montserrat_14, C_ACCENT, 0, -150, "MENU");
  // Either side: leave the game (asks first) and the dial's own settings.
  mn.cog = roundBtn(root, MN_TOPX, MN_TOPY, 46, lv_color_hex(0x2A2A2A), LV_SYMBOL_SETTINGS);
  mn.leave = roundBtn(root, -MN_TOPX, MN_TOPY, 46, lv_color_hex(0x6A1E1E), LV_SYMBOL_HOME);
  wheelBuild(mn.wheel, root, mn.n, menuItem, 1);
  wheelDraw(mn.wheel);
  backBtn();
}

void showSettings(bool fromGame) {
  mn.fromGame = fromGame;
  showMenu(true);
}

static void menuTap(uint32_t now, int forceId = -1);
static void showHistory();

void showPlayAgain(uint32_t now) {
  showMenu();
  menuTap(now, M_RESTART);
}

void menuKnob(int d) {
  if (mn.cf) return;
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

// Rejoin / leave / take over all restart the link in a new role.
static void becomeHost() {
  S->linkMode = LINK_HOST; g_settingsDirty = true;
  link_set_identity(S->dialName, S->hostPin);
  link_begin(G, LINK_HOST, S->seatMask);
}
static void goSolo() {
  S->linkMode = LINK_OFF; S->seatMask = 0; g_settingsDirty = true;
  link_begin(G, LINK_OFF, 0);
}

static void undoLast(uint32_t now) {
  const Event* e = G->lastEvent();
  Event ev = e ? *e : Event{};
  if (!e || !G->undo()) { haptic(Buzz::Edge); return; }
  gv.field = F_LIFE;
  if (ev.field == F_MONARCH) link_local_abs(F_MONARCH, G->s.monarch, now);
  else if (ev.field == F_DAYNIGHT) link_local_abs(F_DAYNIGHT, G->s.dayNight, now);
  else if (ev.field == F_TURN) {   // put the turn back on every dial
    if (G->s.turn == NOBODY) link_local_turn(0, 3, now);
    else link_local_turn(G->s.turn, (int16_t)(16 + (G->s.turnNum > 30000 ? 30000 : G->s.turnNum)), now);
  }
  else link_local_change(ev.player, ev.field, -ev.delta, now);
}

static void menuTap(uint32_t now, int forceId) {
  uint8_t id = forceId >= 0 ? forceId : mn.ids[mn.wheel.idx];
  bool ok = mn.confirm;
  mn.confirm = false;
  haptic(Buzz::Press);
  switch (id) {
    case M_BACK: if (mn.settingsOnly) { if (mn.fromGame) showMenu(); else showStart(); } else showGame(); return;
    case M_SETTINGS: showSettings(true); return;
    case M_VIEW: gv.view = gv.view == View::Arena ? View::Solo : View::Arena; showGame(); return;
    case M_UNDO: undoLast(now); break;
    case M_HISTORY: showHistory(); return;
    case M_DICE: showDice(true); return;
    case M_MONARCH: G->setMonarch(G->s.sel, now); link_local_abs(F_MONARCH, G->s.monarch, now); break;
    case M_DAYNIGHT: G->cycleDayNight(now); link_local_abs(F_DAYNIGHT, G->s.dayNight, now); break;
    case M_LINK: break;   // status only
    case M_FINDTABLE: link_forget(); showJoining(); return;
    case M_NAMES: showRosterManager(); return;
    case M_ROLL:
      if (G->s.nPlayers > 1) gv.view = View::Arena;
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
      const int nl = sizeof TURN_LIMITS;
      int k = 0;
      for (int i = 0; i < nl; i++) if (TURN_LIMITS[i] == G->turnLimit()) k = i;
      G->s.timerCfg = (G->s.timerCfg & 0x80) | TURN_LIMITS[(k + 1) % nl];
      G->dirty = true;
      link_local_change(0, F_TIMERCFG, G->s.timerCfg, now);
      break;
    }
    case M_ADDDIAL:
      // This game becomes a table; other dials join it from Multi-dial > Join, mid-game is fine.
      becomeHost();
      showSeats(true);
      return;
    case M_TAKEOVER:
      if (!ok) { confirmShow(id); return; }
      // Keep the table's PIN so the other dials can follow us automatically.
      cpyStr(S->hostPin, link_join_pin(), sizeof S->hostPin);
      // We also take the leaving host's players (owner 1), so nobody is left without a dial.
      if (S->seatMask) {
        for (int i = 0; i < G->s.nPlayers; i++) if (link_owner(i) == 1 || link_owner(i) == 0) S->seatMask |= 1 << i;
        if (S->seatMask == (1 << G->s.nPlayers) - 1) S->seatMask = 0;   // everyone: same as "All players"
      }
      storage_clear_join();
      becomeHost();
      haptic(Buzz::Long);
      showGame();
      return;
    case M_SOLO:
      if (!ok) { confirmShow(id); return; }
      if (link_mode() == LINK_JOIN) storage_clear_join();
      goSolo();
      haptic(Buzz::Long);
      showGame();
      return;
    case M_SEAT: showSeats(); return;
    case M_RESTART: {
      if (!ok) { confirmShow(id); return; }
      uint8_t cfg = G->s.timerCfg;
      G->reset();
      G->s.timerCfg = cfg;                          // keep the table's turn-clock choice
      link_new_game();
      gv.field = F_LIFE;
      setPendingRoll(G->s.nPlayers > 1);            // who goes first this time?
      if (G->s.nPlayers > 1) gv.view = View::Arena;
      showGame();
      return;
    }
    case M_NEW: showStart(); return;
    case M_LEAVE:
      if (!ok) { confirmShow(id); return; }
      if (link_mode() == LINK_JOIN) link_forget();
      else if (link_mode() == LINK_HOST) goSolo();   // stop hosting; the others can take over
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

static bool nearPoint(const GestEvt& e, int x, int y, int r) {
  int dx = e.x - (LCD_W / 2 + x), dy = e.y - (LCD_H / 2 + y);
  return dx * dx + dy * dy < r * r;
}

void menuGesture(const GestEvt& e, uint32_t now) {
  if (mn.cf) {     // "are you sure?": Cancel on the left, the action on the right
    if (e.g == Gest::Tap && e.y > LCD_H / 2 + 20) {
      uint8_t id = mn.cfId;
      confirmClose();
      if (e.x > LCD_W / 2) { mn.confirm = true; menuTap(now, id); }
      else haptic(Buzz::Press);
    } else if (isBack(e)) { confirmClose(); haptic(Buzz::Press); }
    return;
  }
  if (e.g == Gest::Tap && mn.cog && !mn.editing) {   // the top row
    if (nearPoint(e, MN_TOPX, MN_TOPY, MN_TOPR)) { haptic(Buzz::Press); showSettings(true); return; }
    if (nearPoint(e, -MN_TOPX, MN_TOPY, MN_TOPR)) { menuTap(now, M_LEAVE); return; }
    if (mn.again && nearPoint(e, 0, MN_AGAINY, MN_AGAINR)) { menuTap(now, M_RESTART); return; }
  }
  if (e.g == Gest::Tap && !mn.editing) {
    int before = mn.wheel.idx;
    if (wheelTapRow(mn.wheel, e.y)) {
      if (mn.wheel.idx != before) {
        mn.confirm = false;
        if (!careful(mn.ids[mn.wheel.idx])) menuTap(now);   // settings change on the first tap
      }
      return;
    }
  }
  if (e.g == Gest::Tap) menuTap(now);
  else if (isBack(e)) {
    haptic(Buzz::Long);
    if (mn.settingsOnly) { if (mn.fromGame) showMenu(); else showStart(); } else showGame();
  }
}

// ---------------------------------------------------------------- history
static Wheel hw;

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
  backBtn();
  if (!G->s.logCount) { label(root, &lv_font_montserrat_20, C_MUTED, 0, 0, "Nothing yet"); return; }
  wheelBuild(hw, root, G->s.logCount, histItem, 0);
  for (int k = 0; k < WSLOTS; k++) setFont(hw.lbl[k], k == 2 ? &lv_font_montserrat_20 : &lv_font_montserrat_14);
  lv_obj_set_width(hw.lbl[2], 280);
  wheelDraw(hw);
}

void historyKnob(int d) { if (G->s.logCount) wheelMove(hw, d); }

void historyGesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Tap && G->s.logCount && wheelTapRow(hw, e.y)) return;
  if (isBack(e) || e.g == Gest::Tap) { haptic(Buzz::Long); showMenu(); }
}
