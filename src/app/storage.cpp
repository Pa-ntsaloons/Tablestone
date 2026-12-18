#include "storage.h"
#include <Preferences.h>
#include <string.h>
#include <stddef.h>

static Preferences prefs;
static constexpr uint32_t SET_MAGIC = 0x4C4B5334;  // "LKS4"

void storage_init() { prefs.begin("lifeknob", false); }   // old project name: kept so saved games survive the rename

bool storage_load_settings(Settings& s) {
  if (prefs.getBytesLength("set") != sizeof(Settings)) return false;
  prefs.getBytes("set", &s, sizeof(Settings));
  return s.magic == SET_MAGIC;
}

void storage_save_settings(const Settings& s0) {
  Settings s = s0;
  s.magic = SET_MAGIC;
  prefs.putBytes("set", &s, sizeof(Settings));
}

// Saved before names grew from 12 to 16 bytes: same layout, each player's name (its last field) 4 bytes shorter.
constexpr int OLD_NAME = 12;
constexpr size_t OLD_PLAYER = sizeof(Player) - (PNAME_LEN - OLD_NAME);
constexpr size_t OLD_GAME = sizeof(GameState) - MAXP * (PNAME_LEN - OLD_NAME);
static_assert(offsetof(Player, name) + PNAME_LEN == sizeof(Player), "name must be Player's last field");
static_assert((MAXP * (PNAME_LEN - OLD_NAME)) % alignof(GameState) == 0, "fields after the players keep their alignment");

static bool loadOldGame(GameState& g) {
  static uint8_t old[OLD_GAME];   // ~3 KB: keep it off the stack
  prefs.getBytes("game", old, OLD_GAME);
  memset(&g, 0, sizeof g);
  size_t head = offsetof(GameState, p), tail = sizeof(GameState) - head - sizeof g.p;
  memcpy(&g, old, head);
  for (int i = 0; i < MAXP; i++) {
    memcpy(&g.p[i], old + head + i * OLD_PLAYER, OLD_PLAYER);
    g.p[i].name[OLD_NAME - 1] = 0;
  }
  memcpy((uint8_t*)&g + head + sizeof g.p, old + head + MAXP * OLD_PLAYER, tail);
  return true;
}

bool storage_load_game(GameState& g) {
  size_t len = prefs.getBytesLength("game");
  if (len == OLD_GAME) loadOldGame(g);
  else if (len == sizeof(GameState)) prefs.getBytes("game", &g, sizeof(GameState));
  else return false;
  for (auto& p : g.p) p.name[PNAME_LEN - 1] = 0;
  return g.magic == Game::MAGIC && g.nPlayers >= 1 && g.nPlayers <= MAXP && g.preset < PS_COUNT;
}

bool storage_load_join(JoinSaved& j) {
  if (prefs.getBytesLength("join") != sizeof(JoinSaved)) return false;
  prefs.getBytes("join", &j, sizeof(JoinSaved));
  j.pin[sizeof j.pin - 1] = 0;
  return true;
}
void storage_save_join(const JoinSaved& j) { prefs.putBytes("join", &j, sizeof(JoinSaved)); }
void storage_clear_join() { prefs.remove("join"); }

bool storage_load_roster(Roster& r) {
  memset(&r, 0, sizeof r);
  size_t len = prefs.getBytesLength("roster");
  struct RosterV1 { uint8_t count; char names[16][OLD_NAME]; };   // before playgroups: 16 short names
  struct RosterV2 {                                               // playgroups, short names
    uint8_t count; char names[32][OLD_NAME]; uint8_t groups[32]; uint8_t groupCount; char groupNames[8][OLD_NAME];
  };
  static_assert(ROSTER_N >= 32 && GROUPS_N >= 8, "old rosters must fit");
  if (len == sizeof(RosterV1)) {
    RosterV1 old;
    prefs.getBytes("roster", &old, sizeof old);
    r.count = old.count <= 16 ? old.count : 0;
    for (int i = 0; i < 16; i++) { memcpy(r.names[i], old.names[i], OLD_NAME); r.names[i][OLD_NAME - 1] = 0; }
    return true;
  }
  if (len == sizeof(RosterV2)) {
    static RosterV2 old;
    prefs.getBytes("roster", &old, sizeof old);
    r.count = old.count <= 32 ? old.count : 0;
    r.groupCount = old.groupCount <= 8 ? old.groupCount : 0;
    for (int i = 0; i < 32; i++) { memcpy(r.names[i], old.names[i], OLD_NAME); r.names[i][OLD_NAME - 1] = 0; }
    memcpy(r.groups, old.groups, 32);
    for (int g = 0; g < 8; g++) { memcpy(r.groupNames[g], old.groupNames[g], OLD_NAME); r.groupNames[g][OLD_NAME - 1] = 0; }
    return true;
  }
  if (len != sizeof(Roster)) return false;
  prefs.getBytes("roster", &r, sizeof(Roster));
  if (r.count > ROSTER_N) r.count = 0;
  if (r.groupCount > GROUPS_N) r.groupCount = 0;
  for (auto& n : r.names) n[PNAME_LEN - 1] = 0;
  for (auto& n : r.groupNames) n[PNAME_LEN - 1] = 0;
  return true;
}

void storage_save_roster(const Roster& r) { prefs.putBytes("roster", &r, sizeof(Roster)); }

void storage_save_game(const GameState& g) { prefs.putBytes("game", &g, sizeof(GameState)); }
