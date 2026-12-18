// Dial-to-dial sync over ESP-NOW (no router). One Host dial owns the game; Join dials pick a table,
// prove the PIN if it has one, then send their changes to the host and mirror what it broadcasts.
#pragma once
#include <stdint.h>
#include "app/game.h"

enum LinkMode : uint8_t { LINK_OFF = 0, LINK_HOST = 1, LINK_JOIN = 2 };
// ROLL: spin to link_roll_winner(). SEAT: the host gave this dial its players (link_seat()).
enum LinkEvents : uint8_t { LINK_CHANGED = 1, LINK_STRUCTURAL = 2, LINK_ROLL = 4, LINK_SEAT = 8 };
enum JoinState : uint8_t { JS_IDLE, JS_SCANNING, JS_JOINING, JS_JOINED, JS_REJECTED };
constexpr int PIN_LEN = 8;     // incl. terminator; PINs are 4 digits

struct TableInfo {
  uint8_t mac[6];
  char name[NAME_LEN];
  bool locked;
  uint8_t preset, nPlayers;
  uint32_t lastSeen;
};

void link_set_identity(const char* dialName, const char* hostPin);   // this dial's name; PIN when hosting
void link_begin(Game* g, uint8_t mode, uint8_t seatMask);
void link_set_seat(uint8_t seatMask);
uint8_t link_seat();                             // this dial's players (joined dial: as the host assigned them)
// Host: the joined dials here now (peer slots), their names, and giving one its players for the next game.
int link_dials(uint8_t* slots, int max);
const char* link_dial_name(uint8_t slot);
void link_assign_seats(uint8_t slot, uint8_t mask);
uint8_t link_poll(uint32_t now);                 // returns LinkEvents bits

// Call after every local change that was applied to the Game.
void link_local_change(uint8_t player, uint8_t field, int16_t delta, uint32_t now);
void link_local_abs(uint8_t field, uint8_t value, uint32_t now);   // F_MONARCH / F_DAYNIGHT absolute
void link_local_turn(uint8_t player, int16_t kind, uint32_t now);   // kind: 1 start, 2 pass, 3 stop, 16+N set (player, round N)
void link_new_game();                            // host: a new game was started locally
void link_local_name(uint8_t player);            // a player name was changed locally

// Join side
int link_tables(TableInfo* out, int max);        // tables (hosts) heard recently
void link_join(const uint8_t* mac, const char* pin);
void link_forget();
const char* link_join_pin();                     // PIN used for the current table (kept when taking over)                              // leave: forget the remembered table
uint8_t link_join_state();
const char* link_host_name();

uint8_t link_mode();
bool link_connected();                           // join: joined and hearing the host; host: always
int link_peers();                                // host: joined dials heard recently
void link_status(char* out, int n);
// Which dial controls player i: 0 = nobody, 1 = host, 2.. = joined dials. Name of that dial or nullptr.
uint8_t link_owner(uint8_t player);
const char* link_owner_name(uint8_t player);

// Roll for first player on every dial at once. The host announces it; a joined dial asks the host and spins when
// the announcement comes back. Returns true if this dial should spin now (host / single dial).
bool link_roll(uint8_t winner);
uint8_t link_roll_winner();

// Saved names: a host shares its own with joined dials, which add them to theirs.
struct Roster;
void link_set_roster(Roster* r);
void link_roster_changed();                      // host: our saved names changed, share them again

// Host: tell joined dials a new game is being set up (they wait instead of asking for players / names).
void link_set_busy(bool busy);
bool link_host_busy();                           // joined dial: our host is setting up a new game
// Host: every joined dial has the current game and has finished choosing its players / names.
bool link_table_ready();

// A dial that was at the table has left: bye = it said so (Leave / stopped hosting), else it went quiet
// (switched off or out of range). Call until false.
bool link_take_left(char* name, int n, bool* bye);
