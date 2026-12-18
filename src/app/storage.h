#pragma once
#include <stdint.h>
#include "app/game.h"

struct Settings {
  uint32_t magic;
  uint8_t brightness;     // 5..100 %
  uint8_t haptics;        // 0..3
  uint8_t dimMinutes;     // 0 = never
  uint8_t faceText;       // rotate arena numbers toward each seat
  uint8_t lastPreset, lastPlayers;
  int16_t lastStart;
  uint8_t linkMode;       // 0 off, 1 host, 2 join
  uint8_t seatMask;       // bit i = this dial controls player i; 0 = shared dial (controls everyone)
  char dialName[NAME_LEN];  // random two-word name on first boot, renameable
  char hostPin[8];          // "" = open table; else 4 digits required to join this dial's table
  uint8_t turnLimit;        // minutes per turn before the dial buzzes; 0 = no limit (fits in old padding)
  uint8_t hideTimer;        // 1 = track turns without showing a clock (fits in old padding)
};

constexpr int ROSTER_N = 32;
constexpr int GROUPS_N = 8;            // playgroups: one bit each in Roster::groups
struct Roster {
  uint8_t count;
  char names[ROSTER_N][PNAME_LEN];     // most recently used first
  uint8_t groups[ROSTER_N];            // bit g = this name is in playgroup g
  uint8_t groupCount;
  char groupNames[GROUPS_N][PNAME_LEN];
};

void storage_init();
struct JoinSaved { uint8_t mac[6]; char pin[8]; };   // the table this dial last joined
bool storage_load_join(JoinSaved& j);
void storage_save_join(const JoinSaved& j);
void storage_clear_join();
bool storage_load_roster(Roster& r);
void storage_save_roster(const Roster& r);
bool storage_load_settings(Settings& s);
void storage_save_settings(const Settings& s);
bool storage_load_game(GameState& g);
void storage_save_game(const GameState& g);
