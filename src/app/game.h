// Game model: pure logic, no UI or hardware. Persisted as one POD blob.
#pragma once
#include <stdint.h>

constexpr int MAXP = 6;
constexpr int NCTR = 4;
constexpr int LOG_N = 128;
constexpr uint8_t NOBODY = 0xFF;
constexpr int NAME_LEN = 12;    // dial names, incl. terminator
constexpr int PNAME_LEN = 16;   // player, saved and playgroup names, incl. terminator (was 12)

// Edit targets ("fields") on a player.
enum : uint8_t {
  F_LIFE = 0,
  F_POISON = 1,
  F_CMD0 = 2,        // F_CMD0 + src*2 + partner  (2..13): commander damage received from player src
  F_CTR0 = 20,       // F_CTR0 + k (20..23): preset counters
  F_MONARCH = 40,    // game-level: player = new monarch, delta = previous monarch
  F_DAYNIGHT = 41,   // game-level: delta = previous state
  F_TIMERCFG = 43,   // game-level: delta = new timerCfg
  F_TURN = 42,       // game-level: player = whose turn now, delta = previous turn player, after = previous turn number
};

enum PresetFlags : uint8_t { PF_POISON = 1, PF_CMD = 2, PF_COUNTUP = 4, PF_MONARCH = 8 };

struct PresetDef {
  const char* name;
  const char* mainLabel;   // "LIFE", "LORE", "LP"...
  int16_t start, step, fastStep, minV, maxV;
  uint8_t flags;
  const char* ctr[NCTR];   // nullptr = unused
};

enum : uint8_t { PS_MTG20, PS_CMDR, PS_YGO, PS_LORCANA, PS_RIFT, PS_FAB, PS_SWU, PS_SORCERY, PS_PAL, PS_OP, PS_CUSTOM,
                 PS_COUNT };
extern const PresetDef PRESETS[PS_COUNT];

struct Player {
  int16_t life;
  int16_t poison;
  int16_t cmd[MAXP][2];
  int16_t ctr[NCTR];
  char name[PNAME_LEN];  // "" = unnamed
};

struct Event {
  uint32_t t;      // seconds since game start
  int16_t delta;
  int16_t after;   // field value after the change
  uint8_t player;
  uint8_t field;
  uint16_t _pad;
};

struct GameState {
  uint32_t magic;
  uint8_t preset, nPlayers, monarch, dayNight;   // dayNight: 0 none, 1 day, 2 night
  int16_t start, step;
  uint8_t sel;
  uint8_t timerCfg;                  // turn clock, shared by every dial: bit 7 = hidden, bits 0-6 = limit in minutes
  uint16_t gameId;                   // changes on every new game; used by dial sync
  Player p[MAXP];
  uint32_t elapsed;                  // seconds of play
  uint8_t turn, first;               // whose turn (NOBODY = not tracking turns), who went first
  uint16_t turnNum;                  // round number: goes up each time play comes back to `first`
  uint32_t turnStart;                // `elapsed` when the current turn began
  uint16_t logHead, logCount;        // ring buffer
  Event log[LOG_N];
};

class Game {
 public:
  GameState s;

  void newGame(uint8_t preset, uint8_t players, int16_t start);
  void reset() { newGame(s.preset, s.nPlayers, s.start); }
  const PresetDef& preset() const { return PRESETS[s.preset]; }

  int16_t get(uint8_t player, uint8_t field) const;
  // Apply a change; merges into the previous log entry if same target within mergeMs. Returns applied delta.
  int16_t adjust(uint8_t player, uint8_t field, int16_t delta, uint32_t nowMs);
  bool undo();
  const Event* lastEvent() const;
  const Event* eventAt(int ageIndex) const;   // 0 = newest
  bool lastIsFresh(uint32_t nowMs) const { return s.logCount && nowMs - lastMs_ < MERGE_MS && !sealed_; }
  void seal() { sealed_ = true; }

  void setMonarch(uint8_t who, uint32_t nowMs);
  void cycleDayNight(uint32_t nowMs);
  void setMonarchAbs(uint8_t who, uint32_t nowMs);
  void setDayNightAbs(uint8_t v, uint32_t nowMs);
  void setName(uint8_t player, const char* name);
  // Turns. startTurns: `who` goes first, round 1. passTurn: next player still in. setTurnAbs: from the host.
  void startTurns(uint8_t who, uint32_t nowMs);
  void passTurn(uint32_t nowMs);
  void setTurnAbs(uint8_t who, uint16_t num, uint8_t first, uint32_t nowMs);
  void stopTurns(uint32_t nowMs);
  uint8_t nextAlive(uint8_t from) const;
  bool timerHidden() const { return s.timerCfg & 0x80; }
  uint8_t turnLimit() const { return s.timerCfg & 0x7F; }
  uint32_t turnSecs() const { return s.turn == NOBODY ? 0 : s.elapsed - s.turnStart; }

  bool isOut(uint8_t i) const;
  bool isWinner(uint8_t i) const;
  // Next edit target after `field` for player i (cycles life -> poison -> cmd... -> counters -> life).
  uint8_t nextField(uint8_t i, uint8_t field) const;
  void fieldName(uint8_t field, char* out, int n) const;

  bool dirty = false;
  static constexpr uint32_t MERGE_MS = 1800;
  static constexpr uint32_t MAGIC = 0x4C4B3034;  // "LK04"

 private:
  int16_t* ref(uint8_t player, uint8_t field);
  void apply(uint8_t player, uint8_t field, int16_t delta);
  void push(uint8_t player, uint8_t field, int16_t delta);
  uint32_t lastMs_ = 0;
  bool sealed_ = true;
};
