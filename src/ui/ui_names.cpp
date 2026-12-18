// Player names (from the saved roster or typed), Settings > Saved names, the round keyboard (names and
// PINs), and "My players" (which players this dial controls).
#include "ui_internal.h"
#include <ctype.h>

Roster roster;

static struct {
  Wheel wheel;
  uint8_t player;
  bool manage;        // opened from Settings: add / rename / delete saved names
  int edit = -1;      // manage: name whose actions are showing (-1 = the list)
  int kbEdit = -1;    // keyboard: name being renamed (-1 = a new one)
  bool delConfirm;
} nm;

// ---------------------------------------------------------------- name a player
// Most recently used names go to the front of the roster.
static void rosterUse(const char* s) {
  if (!s[0]) return;
  int at = -1;
  for (int i = 0; i < roster.count; i++) if (!strcmp(roster.names[i], s)) at = i;
  int last = at >= 0 ? at : (roster.count < ROSTER_N ? roster.count++ : ROSTER_N - 1);
  for (int i = last; i > 0; i--) memcpy(roster.names[i], roster.names[i - 1], NAME_LEN);
  cpyStr(roster.names[0], s, NAME_LEN);
  storage_save_roster(roster);
}

static void assignName(const char* s) {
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

void showNames(uint8_t player) {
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

// ---------------------------------------------------------------- Settings > Saved names: add, rename, delete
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

static void showRoster(int focus = -1) {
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

void showRosterManager() {
  nm.edit = -1;
  showRoster();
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

// Leave one name's actions, back to the list with that name highlighted.
static void rosterToList() {
  int back = nm.edit + 1;
  nm.edit = -1;
  showRoster(back);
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
    } else rosterToList();
    return;
  }
  if (i == 0) { nm.kbEdit = -1; showKeys(KB_ROSTER, true); }
  else if (i <= roster.count) { nm.edit = i - 1; showRoster(0); }
  else { nm.manage = false; showMenu(true); }
}

static void rosterBack() {
  if (nm.edit >= 0) rosterToList();
  else { nm.manage = false; showMenu(true); }
}

static void namesTap() {
  if (nm.manage) { rosterTap(); return; }
  int i = nm.wheel.idx;
  haptic(Buzz::Press);
  if (i == 0) showKeys(KB_PLAYER);
  else if (i <= roster.count) { char s[NAME_LEN]; memcpy(s, roster.names[i - 1], NAME_LEN); assignName(s); }
  else if (i == roster.count + 1) assignName("");
  else showGame();
}

void namesKnob(int d) { wheelMove(nm.wheel, d); }

void namesGesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Tap && wheelTapRow(nm.wheel, e.y)) return;
  if (e.g == Gest::Tap) namesTap();
  else if (isBack(e)) { haptic(Buzz::Long); if (nm.manage) rosterBack(); else showGame(); }
}

// ---------------------------------------------------------------- round keyboard
// Keys around the edge. Tap a key, or turn the knob and tap the middle. Letters for player / dial names,
// digits for table PINs.
static const char* LETTERS[] = {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P",
                                "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z", "-", "_", LV_SYMBOL_BACKSPACE,
                                LV_SYMBOL_OK};
static const char* DIGITS[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, LV_SYMBOL_OK};
constexpr int MAXKEYS = 30;
constexpr int PIN_LEN_DIGITS = 4;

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
static bool isOkKey(int k) { return k == kb.n - 1; }
static bool isDelKey(int k) { return k == kb.n - 2; }

static void keysHighlight(int k) {
  lv_obj_set_style_border_color(kb.btn[kb.hl], lv_color_black(), 0);
  kb.hl = ((k % kb.n) + kb.n) % kb.n;
  lv_obj_set_style_border_color(kb.btn[kb.hl], C_ACCENT, 0);
}

static void keysText() {
  char b[NAME_LEN + 8];
  if (kbPin()) {
    int len = strlen(kb.buf), l = 0;
    for (int i = 0; i < PIN_LEN_DIGITS; i++)
      l += snprintf(b + l, sizeof b - l, "%c%s", i < len ? kb.buf[i] : '_', i < PIN_LEN_DIGITS - 1 ? " " : "");
  } else {
    snprintf(b, sizeof b, "%s_", kb.buf);
  }
  setText(kb.text, b);
}

void showKeys(uint8_t mode, bool fromSettings) {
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
    lv_color_t bg = isOkKey(k) ? lv_color_hex(0x1F7A3A) : isDelKey(k) ? lv_color_hex(0x5A1E1E) : lv_color_hex(0x262626);
    lv_obj_t* b = roundBtn(root, (int)lroundf(rad * cosf(a)), (int)lroundf(rad * sinf(a)), bs, bg);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, lv_color_black(), 0);
    const char* cap = (!kbPin() && !strcmp(kb.keys[k], "_")) ? "spc" : kb.keys[k];
    bool word = strlen(cap) > 1 && cap[0] != (char)0xEF;   // "spc" (symbols are multi-byte but one glyph)
    label(b, kbPin() ? &lv_font_montserrat_28 : (word ? &lv_font_montserrat_14 : &lv_font_montserrat_20), C_TXT, 0, 0, cap);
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
  bool pin = kbPin();   // the PIN pad's keys sit further in, so its middle is a little tighter
  label(root, &lv_font_montserrat_14, tc, 0, pin ? -40 : -48, t);
  kb.text = label(root, &lv_font_montserrat_28, C_TXT, 0, pin ? -6 : -10);
  label(root, &lv_font_montserrat_14, C_MUTED, 0, pin ? 30 : 34, pin ? "tap digits" : "tap letters");
  label(root, &lv_font_montserrat_14, C_FAINT, 0, pin ? 50 : 54, "or turn + tap here");
  kb.hl = 0;
  keysHighlight(0);
  keysText();
}

void showJoinPin(const uint8_t* mac, const char* tableName) {
  memcpy(kb.joinMac, mac, 6);
  cpyStr(kb.joinName, tableName, NAME_LEN);
  showKeys(KB_JOINPIN);
}

static void keysBack() {
  switch (kb.mode) {
    case KB_PLAYER: showNames(nm.player); break;
    case KB_ROSTER: showRoster(0); break;
    case KB_DIAL: showMenu(true); break;
    case KB_HOSTPIN: if (kb.fromSettings) showMenu(true); else showLock(); break;
    default: showJoining(); break;
  }
}

// OK: use what was typed.
static void keysDone() {
  haptic(Buzz::Long);
  switch (kb.mode) {
    case KB_PLAYER: assignName(kb.buf); break;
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
}

static void keyPress(int k) {
  int len = strlen(kb.buf);
  if (isOkKey(k)) {
    if ((kbPin() && len != PIN_LEN_DIGITS) || !len) { haptic(Buzz::Edge); return; }
    keysDone();
    return;
  }
  if (isDelKey(k)) {
    if (len) kb.buf[len - 1] = 0; else haptic(Buzz::Edge);
  } else if (len < (kbPin() ? PIN_LEN_DIGITS : NAME_LEN - 1)) {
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

static void keysTap(int16_t x, int16_t y) {
  if (touchDist(x, y) < (kbPin() ? 95 : 110)) { keyPress(kb.hl); return; }   // the middle: the highlighted key
  int k = nearestAngle(touchAngle(x, y), kb.n, keyAngle);
  keysHighlight(k);
  keyPress(k);
}

void keysKnob(int d) { keysHighlight(kb.hl + d); haptic(Buzz::Tick); }

void keysGesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Tap) keysTap(e.x, e.y);
  else if (isBack(e)) { haptic(Buzz::Long); keysBack(); }
}

// ---------------------------------------------------------------- "My players" (which players this dial controls)
static Wheel seatsW;
static bool seatsThenGame = false;

static void seatsItem(int i, char* out, int n) {
  int np = G->s.nPlayers;
  if (i == 0) snprintf(out, n, "%sAll players", S->seatMask == 0 ? LV_SYMBOL_OK " " : "");
  else if (i <= np) {
    char nmb[NAME_LEN + 8];
    displayName(i - 1, nmb, sizeof nmb);
    snprintf(out, n, "%s%s", (S->seatMask >> (i - 1)) & 1 ? LV_SYMBOL_OK " " : "", nmb);
  } else snprintf(out, n, "Done");
}

void showSeats(bool thenGame) {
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

void seatsKnob(int d) { wheelMove(seatsW, d); }

void seatsGesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Tap && wheelTapRow(seatsW, e.y)) return;
  if (e.g == Gest::Tap) seatsTap();
  else if (isBack(e)) { haptic(Buzz::Long); showMenu(); }
}
