// Player names (from the saved roster or typed), Settings > Saved names with playgroup folders, the round
// keyboard (names and PINs), and "My players" (which players this dial controls).
#include "ui_internal.h"
#include <ctype.h>

Roster roster;

// What a row of the names wheel does. The rows are rebuilt each time the list is shown.
enum RowK : uint8_t {
  R_NEWNAME, R_NEWGROUP, R_GROUP, R_NAME, R_NONAME, R_BACK, R_DONE, R_SEAT,   // lists
  R_RENAME, R_TOGGLE, R_DELETE,                                                // one name's actions
  R_PICK, R_MEMBERS, R_GRENAME, R_GDELETE,                                     // one playgroup's actions
};
struct Row { uint8_t k, v; };
constexpr int MAX_ROWS = ROSTER_N + GROUPS_N + 6;

static struct {
  Wheel wheel;
  Row rows[MAX_ROWS];
  int nRows;
  uint8_t player;
  bool manage;        // opened from Settings: add / rename / delete saved names and playgroups
  int group = -1;     // inside this playgroup's folder (-1 = all names)
  int edit = -1;      // manage: name whose actions are showing (-1 = a list)
  bool pick;          // manage: ticking which names are in the open playgroup
  int kbEdit = -1;    // keyboard: name or playgroup being renamed (-1 = a new one)
  bool delConfirm;
  uint8_t chain;      // naming seats in turn (Skip / Done): CH_SETUP or CH_JOIN
  int chainGroup = -1;            // ...from this playgroup only (chosen in setup)
  int chainN;                     // setup: players in the game being set up
  char (*chainBuf)[PNAME_LEN];    // setup: where the names go (the game doesn't exist yet)
  uint8_t chainMask;              // setup: the seats to name (0 = all but those a joined dial runs)
} nm;

// Naming seats in turn. Setup: before the game starts, into setup's list (a joined dial's players are left to it).
// Join: the host started a new game; name the players this dial controls.
enum : uint8_t { CH_NONE, CH_SETUP, CH_JOIN };

static int seatCount() { return nm.chain == CH_SETUP ? nm.chainN : G->s.nPlayers; }
static const char* seatName(int p) { return nm.chain == CH_SETUP ? nm.chainBuf[p] : G->s.p[p].name; }

static bool chainSeat(int p) {
  if (p < 0 || p >= seatCount()) return false;
  if (nm.chain == CH_JOIN) return mine(p);
  if (nm.chainMask) return (nm.chainMask >> p) & 1;
  return !(link_mode() == LINK_HOST && link_owner(p) >= 2);   // a joined dial names its own players
}

// ---------------------------------------------------------------- roster changes
static void saveRoster() {
  storage_save_roster(roster);
  link_roster_changed();   // hosting: the joined dials get the change too
}

static bool inGroup(int i, int g) { return (roster.groups[i] >> g) & 1; }

static int groupSize(int g) {
  int n = 0;
  for (int i = 0; i < roster.count; i++) n += inGroup(i, g);
  return n;
}

static int findName(const char* s) {
  for (int i = 0; i < roster.count; i++) if (!strcmp(roster.names[i], s)) return i;
  return -1;
}

// Put a name at the front (most recent first), keeping its playgroups; a new one pushes out the oldest when full.
static int rosterFront(const char* s, uint8_t addGroups) {
  int at = findName(s);
  uint8_t bits = at >= 0 ? roster.groups[at] : 0;
  int last = at >= 0 ? at : (roster.count < ROSTER_N ? roster.count++ : ROSTER_N - 1);
  for (int i = last; i > 0; i--) {
    memcpy(roster.names[i], roster.names[i - 1], PNAME_LEN);
    roster.groups[i] = roster.groups[i - 1];
  }
  cpyStr(roster.names[0], s, PNAME_LEN);
  roster.groups[0] = bits | addGroups;
  saveRoster();
  return 0;
}

static void rosterDelete(int i) {
  for (int k = i; k < roster.count - 1; k++) {
    memcpy(roster.names[k], roster.names[k + 1], PNAME_LEN);
    roster.groups[k] = roster.groups[k + 1];
  }
  roster.count--;
  saveRoster();
}

// Remove a playgroup; its names stay saved. Higher playgroups move down one bit.
static void groupDelete(int g) {
  for (int i = 0; i < roster.count; i++) {
    uint8_t b = roster.groups[i];
    roster.groups[i] = (b & ((1 << g) - 1)) | ((b >> (g + 1)) << g);
  }
  for (int k = g; k < roster.groupCount - 1; k++) memcpy(roster.groupNames[k], roster.groupNames[k + 1], PNAME_LEN);
  roster.groupCount--;
  saveRoster();
}

static uint8_t groupBit() { return nm.group >= 0 ? 1 << nm.group : 0; }

// ---------------------------------------------------------------- the list
static void addRow(uint8_t k, uint8_t v = 0) {
  if (nm.nRows < MAX_ROWS) nm.rows[nm.nRows++] = {k, v};
}

// Naming seats in turn: a name already given to an earlier seat isn't offered again.
static bool takenEarlier(int i) {
  if (!nm.chain) return false;
  for (int p = 0; p < seatCount(); p++) if (p != nm.player && !strcmp(seatName(p), roster.names[i])) return true;
  return false;
}

static void addNames() {
  for (int i = 0; i < roster.count; i++)
    if ((nm.group < 0 || inGroup(i, nm.group)) && !takenEarlier(i)) addRow(R_NAME, i);
}

static void buildRows() {
  nm.nRows = 0;
  if (!nm.manage) {                                     // naming a player in a game
    if (nm.chain && nm.chainGroup >= 0) {   // setup chose a playgroup: pick who sits here from it
      addNames();
      addRow(R_NEWNAME);
      addRow(R_NONAME);
    } else if (nm.group >= 0) {
      if (!nm.chain && groupSize(nm.group)) addRow(R_SEAT);
      addNames();
      addRow(R_NEWNAME);
    } else {
      addRow(R_NEWNAME);
      for (int g = 0; g < roster.groupCount; g++) addRow(R_GROUP, g);
      addNames();
      addRow(R_NONAME);
    }
    addRow(R_BACK);
  } else if (nm.edit >= 0) {                            // one saved name
    addRow(R_RENAME);
    for (int g = 0; g < roster.groupCount; g++) addRow(R_TOGGLE, g);
    addRow(R_DELETE);
    addRow(R_BACK);
  } else if (nm.pick) {                                 // which names are in this playgroup
    for (int i = 0; i < roster.count; i++) addRow(R_PICK, i);
    addRow(R_DONE);
  } else if (nm.group >= 0) {                           // one playgroup
    addRow(R_NEWNAME);
    addNames();
    if (roster.count) addRow(R_MEMBERS);
    addRow(R_GRENAME);
    addRow(R_GDELETE);
    addRow(R_BACK);
  } else {                                              // Settings > Saved names
    addRow(R_NEWNAME);
    if (roster.groupCount < GROUPS_N) addRow(R_NEWGROUP);
    for (int g = 0; g < roster.groupCount; g++) addRow(R_GROUP, g);
    addNames();
    addRow(R_BACK);
  }
}

static int rowOf(uint8_t k, int v = 0) {
  for (int i = 0; i < nm.nRows; i++) if (nm.rows[i].k == k && nm.rows[i].v == v) return i;
  return -1;
}

static void rowText(int i, char* out, int n) {
  const Row& r = nm.rows[i];
  switch (r.k) {
    case R_NEWNAME: snprintf(out, n, nm.manage ? "+ Add name" : "+ New name"); break;
    case R_NEWGROUP: snprintf(out, n, "+ New playgroup"); break;
    case R_GROUP: snprintf(out, n, LV_SYMBOL_DIRECTORY " %s (%d)", roster.groupNames[r.v], groupSize(r.v)); break;
    case R_NAME: snprintf(out, n, "%s", roster.names[r.v]); break;
    case R_NONAME: snprintf(out, n, nm.chain ? "Skip" : "No name"); break;
    case R_BACK: snprintf(out, n, nm.chain && (nm.group < 0 || nm.chainGroup >= 0) ? "Done" : "Back"); break;
    case R_DONE: snprintf(out, n, "Done"); break;
    case R_SEAT: snprintf(out, n, "Seat group from P%d", nm.player + 1); break;
    case R_RENAME: snprintf(out, n, "Rename"); break;
    case R_TOGGLE:
      snprintf(out, n, inGroup(nm.edit, r.v) ? LV_SYMBOL_OK " In %s" : "Add to %s", roster.groupNames[r.v]);
      break;
    case R_DELETE: snprintf(out, n, nm.delConfirm ? "Tap again to delete" : "Delete"); break;
    case R_PICK:
      snprintf(out, n, "%s%s", inGroup(r.v, nm.group) ? LV_SYMBOL_OK " " : "", roster.names[r.v]);
      break;
    case R_MEMBERS: snprintf(out, n, "Choose names"); break;
    case R_GRENAME: snprintf(out, n, "Rename playgroup"); break;
    case R_GDELETE: snprintf(out, n, nm.delConfirm ? "Tap again to delete" : "Delete playgroup"); break;
  }
}

// Show the list for the current state. focus: a row number, or -1 for the natural first row.
static void showList(int focus = -1) {
  cur = Scr::Names;
  nm.delConfirm = false;
  buildRows();
  newRoot();
  // Renaming one player in a game turns to face them; naming everyone at the start stays upright (one person
  // usually does it, or the dial is passed round).
  if (!nm.manage && !nm.chain) faceSeat(nm.player);
  char t[48];
  lv_color_t tc = C_ACCENT;
  if (!nm.manage) {
    tc = pcol(nm.player);
    int k = 0, m = 0;
    for (int p = 0; p < seatCount(); p++) if (chainSeat(p)) { m++; if (p <= nm.player) k++; }
    if (nm.chain && (nm.group < 0 || nm.chainGroup >= 0))
      snprintf(t, sizeof t, "WHO'S PLAYER %d?  (%d/%d)", nm.player + 1, k, m);
    else if (nm.group >= 0) snprintf(t, sizeof t, "P%d  " LV_SYMBOL_DIRECTORY " %s", nm.player + 1, roster.groupNames[nm.group]);
    else snprintf(t, sizeof t, "NAME FOR PLAYER %d", nm.player + 1);
  } else if (nm.edit >= 0) snprintf(t, sizeof t, "%s", roster.names[nm.edit]);
  else if (nm.pick) snprintf(t, sizeof t, "IN %s", roster.groupNames[nm.group]);
  else if (nm.group >= 0) snprintf(t, sizeof t, LV_SYMBOL_DIRECTORY " %s", roster.groupNames[nm.group]);
  else snprintf(t, sizeof t, "SAVED NAMES (%d/%d)", roster.count, ROSTER_N);
  label(root, &lv_font_montserrat_14, tc, 0, -150, t);
  if (focus < 0 || focus >= nm.nRows) {
    focus = 0;
    if (!nm.manage && nm.group < 0 && nm.nRows > 3) focus = 1;   // skip "+ New name" when there's a list
    if (nm.chain)                                                 // this seat already has a name: start on it
      for (int i = 0; i < nm.nRows; i++)
        if (nm.rows[i].k == R_NAME && !strcmp(roster.names[nm.rows[i].v], seatName(nm.player))) focus = i;
  }
  wheelBuild(nm.wheel, root, nm.nRows, rowText, focus);
  wheelDraw(nm.wheel);
  backBtn();
}

static void showSeatNames(uint8_t player) {
  nm.manage = false;
  nm.group = nm.chain ? nm.chainGroup : -1;
  nm.edit = -1;
  nm.pick = false;
  nm.player = player;
  showList();
}

void showNames(uint8_t player) {
  nm.chain = CH_NONE;
  nm.chainGroup = -1;
  showSeatNames(player);
}

static void chainFinish() {
  uint8_t c = nm.chain;
  nm.chain = CH_NONE;
  if (c == CH_SETUP) setupNamesDone(); else showGame();
}

// On to the next seat to name, or done after the last.
static void chainFrom(int p) {
  for (; p < seatCount(); p++) if (chainSeat(p)) { showSeatNames(p); return; }
  chainFinish();
}
static void chainNext() { chainFrom(nm.player + 1); }

void showNamesForSetup(int group, int players, char (*names)[PNAME_LEN], uint8_t mask) {
  nm.chain = CH_SETUP;
  nm.chainMask = mask;
  nm.chainGroup = group >= 0 && group < roster.groupCount ? group : -1;
  nm.chainN = players;
  nm.chainBuf = names;
  chainFrom(0);
}

bool namingForSetup() { return nm.chain == CH_SETUP; }
bool namingForJoin() { return nm.chain == CH_JOIN; }

// Names changed on another dial while this one is naming its players: redraw the list, same row highlighted.
void namesRefresh() {
  if (cur != Scr::Names || !nm.chain || nm.wheel.idx >= nm.nRows) return;
  Row r = nm.rows[nm.wheel.idx];
  buildRows();
  int f = rowOf(r.k, r.v);
  showList(f >= 0 ? f : -1);
}

void showNamesForJoin() {
  nm.chain = CH_JOIN;
  nm.chainGroup = -1;
  chainFrom(0);
}

void showRosterManager() {
  nm.manage = true;
  nm.group = -1;
  nm.edit = -1;
  nm.pick = false;
  showList();
}

// ---------------------------------------------------------------- choosing
static void assignName(const char* s) {
  if (nm.chain == CH_SETUP) {
    cpyStr(nm.chainBuf[nm.player], s, PNAME_LEN);
    if (s[0]) rosterFront(s, groupBit());
    haptic(Buzz::Long);
    chainNext();
    return;
  }
  G->setName(nm.player, s);
  if (s[0]) rosterFront(s, groupBit());
  link_local_name(nm.player);
  haptic(Buzz::Long);
  if (nm.chain) chainNext(); else showGame();
}

// Name players in turn, starting at the one being named, with the playgroup's names (only players this dial controls).
static void seatGroup() {
  int np = G->s.nPlayers, p = nm.player, done = 0;
  for (int i = 0; i < roster.count && done < np; i++) {
    if (!inGroup(i, nm.group)) continue;
    while (done < np && !mine(p)) { p = (p + 1) % np; done++; }
    if (done >= np) break;
    G->setName(p, roster.names[i]);
    link_local_name(p);
    p = (p + 1) % np;
    done++;
  }
  haptic(Buzz::Long);
  showGame();
}

// Up one level, with the row we came from highlighted.
static void namesBack() {
  if (nm.chain) {
    if (nm.group >= 0 && nm.chainGroup < 0) { int g = nm.group; nm.group = -1; buildRows(); showList(rowOf(R_GROUP, g)); }
    else if (nm.chain == CH_SETUP) { nm.chain = CH_NONE; setupNamesBack(); }   // back to WHO'S PLAYING
    else chainFinish();
    return;
  }
  if (nm.edit >= 0) { int e = nm.edit; nm.edit = -1; buildRows(); showList(rowOf(R_NAME, e)); return; }
  if (nm.pick) { nm.pick = false; buildRows(); showList(rowOf(R_MEMBERS)); return; }
  if (nm.group >= 0) { int g = nm.group; nm.group = -1; buildRows(); showList(rowOf(R_GROUP, g)); return; }
  if (nm.manage) { nm.manage = false; showMenu(true); }
  else showGame();
}

static void namesTap() {
  if (nm.wheel.idx < 0 || nm.wheel.idx >= nm.nRows) return;
  Row r = nm.rows[nm.wheel.idx];
  haptic(Buzz::Press);
  switch (r.k) {
    case R_NEWNAME: nm.kbEdit = -1; if (nm.manage) showKeys(KB_ROSTER, true); else showKeys(KB_PLAYER); break;
    case R_NEWGROUP: nm.kbEdit = -1; showKeys(KB_GROUP, true); break;
    case R_GROUP: nm.group = r.v; showList(); break;
    case R_NAME:
      if (nm.manage) { nm.edit = r.v; showList(); }
      else { char s[PNAME_LEN]; memcpy(s, roster.names[r.v], PNAME_LEN); assignName(s); }
      break;
    case R_NONAME: if (nm.chain) chainNext(); else assignName(""); break;   // Skip leaves the seat as it is
    case R_SEAT: seatGroup(); break;
    case R_BACK: case R_DONE:
      if (nm.chain && (nm.group < 0 || nm.chainGroup >= 0)) chainFinish();   // Done: the rest stay as they are
      else namesBack();
      break;
    case R_RENAME: nm.kbEdit = nm.edit; showKeys(KB_ROSTER, true); break;
    case R_TOGGLE:
      roster.groups[nm.edit] ^= 1 << r.v;
      saveRoster();
      wheelDraw(nm.wheel);
      break;
    case R_PICK:
      roster.groups[r.v] ^= 1 << nm.group;
      saveRoster();
      wheelDraw(nm.wheel);
      break;
    case R_DELETE: {
      if (!nm.delConfirm) { nm.delConfirm = true; wheelDraw(nm.wheel); return; }
      int e = nm.edit;
      rosterDelete(e);
      haptic(Buzz::Long);
      nm.edit = -1;
      buildRows();
      int f = rowOf(R_NAME, e);                       // the next name along, else the one before
      if (f < 0 && e > 0) f = rowOf(R_NAME, e - 1);
      showList(f);
      break;
    }
    case R_MEMBERS: nm.pick = true; showList(); break;
    case R_GRENAME: nm.kbEdit = nm.group; showKeys(KB_GROUP, true); break;
    case R_GDELETE: {
      if (!nm.delConfirm) { nm.delConfirm = true; wheelDraw(nm.wheel); return; }
      int g = nm.group;
      groupDelete(g);
      haptic(Buzz::Long);
      nm.group = -1;
      buildRows();
      int f = rowOf(R_GROUP, g < roster.groupCount ? g : g - 1);
      showList(f >= 0 ? f : 0);
      break;
    }
  }
}

void namesKnob(int d) {
  bool was = nm.delConfirm;
  nm.delConfirm = false;
  if (!wheelMove(nm.wheel, d) && was) wheelDraw(nm.wheel);
}

void namesGesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Tap && wheelTapRow(nm.wheel, e.y)) { nm.delConfirm = false; wheelDraw(nm.wheel); return; }
  if (e.g == Gest::Tap) namesTap();
  else if (isBack(e)) { haptic(Buzz::Long); namesBack(); }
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
  char buf[PNAME_LEN];
  int hl, n;
  const char** keys;
  lv_obj_t* btn[MAXKEYS];
  lv_obj_t* text;
  lv_obj_t* count;     // "4/15": letters typed out of the most allowed
  uint8_t mode;
  bool fromSettings;
  uint8_t joinMac[6];
  char joinName[NAME_LEN];
} kb;

static bool kbPin() { return kb.mode == KB_HOSTPIN || kb.mode == KB_JOINPIN; }
// Longest text for this keyboard: PINs are 4 digits, dial names are shorter than player / saved names.
static int kbMax() { return kbPin() ? PIN_LEN_DIGITS : kb.mode == KB_DIAL ? NAME_LEN - 1 : PNAME_LEN - 1; }
static float keyAngle(int k) { return -90.0f + k * 360.0f / kb.n; }
static bool isOkKey(int k) { return k == kb.n - 1; }
static bool isDelKey(int k) { return k == kb.n - 2; }

static void keysHighlight(int k) {
  lv_obj_set_style_border_color(kb.btn[kb.hl], lv_color_black(), 0);
  kb.hl = ((k % kb.n) + kb.n) % kb.n;
  lv_obj_set_style_border_color(kb.btn[kb.hl], C_ACCENT, 0);
}

static void keysText() {
  char b[PNAME_LEN + 8];
  if (kbPin()) {
    int len = strlen(kb.buf), l = 0;
    for (int i = 0; i < PIN_LEN_DIGITS; i++)
      l += snprintf(b + l, sizeof b - l, "%c%s", i < len ? kb.buf[i] : '_', i < PIN_LEN_DIGITS - 1 ? " " : "");
  } else {
    int len = strlen(kb.buf);
    snprintf(b, sizeof b, len < kbMax() ? "%s_" : "%s", kb.buf);
    setFont(kb.text, len > 10 ? &lv_font_montserrat_20 : &lv_font_montserrat_28);   // long names still fit inside the keys
    char c[12];
    snprintf(c, sizeof c, "%d/%d", len, kbMax());
    setText(kb.count, c);
    setColor(kb.count, len >= kbMax() ? lv_color_hex(0xE0A030) : C_FAINT);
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
  if (mode == KB_PLAYER && !nm.chain) faceSeat(nm.player);
  kb.buf[0] = 0;
  if (mode == KB_DIAL) cpyStr(kb.buf, S->dialName, NAME_LEN);
  if (mode == KB_ROSTER && nm.kbEdit >= 0 && nm.kbEdit < roster.count) cpyStr(kb.buf, roster.names[nm.kbEdit], PNAME_LEN);
  if (mode == KB_GROUP && nm.kbEdit >= 0 && nm.kbEdit < roster.groupCount)
    cpyStr(kb.buf, roster.groupNames[nm.kbEdit], PNAME_LEN);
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
    case KB_GROUP: snprintf(t, sizeof t, nm.kbEdit >= 0 ? "RENAME PLAYGROUP" : "NEW PLAYGROUP"); break;
    case KB_HOSTPIN: snprintf(t, sizeof t, "CHOOSE A 4-DIGIT PIN"); break;
    default: snprintf(t, sizeof t, "PIN FOR %s", kb.joinName); break;
  }
  bool pin = kbPin();   // the PIN pad's keys sit further in, so its middle is a little tighter
  label(root, &lv_font_montserrat_14, tc, 0, pin ? -40 : -48, t);
  kb.text = label(root, &lv_font_montserrat_28, C_TXT, 0, pin ? -6 : -10);
  kb.count = pin ? nullptr : label(root, &lv_font_montserrat_14, C_FAINT, 0, 14);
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
    case KB_PLAYER: case KB_ROSTER: case KB_GROUP: showList(nm.wheel.idx); break;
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
      int at = nm.kbEdit;
      if (at >= 0 && at < roster.count) { cpyStr(roster.names[at], kb.buf, PNAME_LEN); saveRoster(); }
      else at = rosterFront(kb.buf, groupBit());
      nm.edit = -1;
      buildRows();
      showList(rowOf(R_NAME, at));
      break;
    }
    case KB_GROUP: {
      if (nm.kbEdit >= 0 && nm.kbEdit < roster.groupCount) {
        cpyStr(roster.groupNames[nm.kbEdit], kb.buf, PNAME_LEN);
        saveRoster();
        buildRows();
        showList(rowOf(R_GRENAME));
        break;
      }
      if (roster.groupCount >= GROUPS_N) { showList(); break; }
      int g = roster.groupCount++;
      cpyStr(roster.groupNames[g], kb.buf, PNAME_LEN);
      for (int i = 0; i < roster.count; i++) roster.groups[i] &= ~(1 << g);
      saveRoster();
      nm.group = g;                                     // open the new folder, ready to choose its names
      buildRows();
      showList(rowOf(R_MEMBERS));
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
  } else if (len < kbMax()) {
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

bool seatsBeforeGame() { return cur == Scr::Seats && seatsThenGame; }

static void seatsItem(int i, char* out, int n) {
  int np = G->s.nPlayers;
  if (i == 0) snprintf(out, n, "%sAll players", S->seatMask == 0 ? LV_SYMBOL_OK " " : "");
  else if (i <= np) {
    char nmb[PNAME_LEN + 8];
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
  backBtn();
}

static void seatsTap() {
  int i = seatsW.idx;
  haptic(Buzz::Press);
  if (i == 0) S->seatMask = 0;
  else if (i <= G->s.nPlayers) S->seatMask ^= (1 << (i - 1));
  else {
    // A joined dial that just picked its players names them next (the host only names its own).
    if (seatsThenGame && link_mode() == LINK_JOIN && S->seatMask) showNamesForJoin();
    else if (seatsThenGame) showGame();
    else showMenu();
    return;
  }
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
