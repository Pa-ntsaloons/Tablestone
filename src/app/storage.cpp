#include "storage.h"
#include <Preferences.h>
#include <string.h>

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

bool storage_load_game(GameState& g) {
  if (prefs.getBytesLength("game") != sizeof(GameState)) return false;
  prefs.getBytes("game", &g, sizeof(GameState));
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
  struct RosterV1 { uint8_t count; char names[16][NAME_LEN]; };   // before playgroups: 16 names, no groups
  if (len == sizeof(RosterV1)) {
    RosterV1 old;
    prefs.getBytes("roster", &old, sizeof old);
    r.count = old.count <= 16 ? old.count : 0;
    memcpy(r.names, old.names, sizeof old.names);
    return true;
  }
  if (len != sizeof(Roster)) return false;
  prefs.getBytes("roster", &r, sizeof(Roster));
  if (r.count > ROSTER_N) r.count = 0;
  if (r.groupCount > GROUPS_N) r.groupCount = 0;
  for (auto& n : r.names) n[NAME_LEN - 1] = 0;
  for (auto& n : r.groupNames) n[NAME_LEN - 1] = 0;
  return true;
}

void storage_save_roster(const Roster& r) { prefs.putBytes("roster", &r, sizeof(Roster)); }

void storage_save_game(const GameState& g) { prefs.putBytes("game", &g, sizeof(GameState)); }
