// Shared pieces of the Tablestone UI. Each screen lives in its own ui_*.cpp; ui.cpp routes input to them.
// Everything runs on one thread (the Arduino loop), so no locking is needed.
#pragma once
#include <Arduino.h>
#include <lvgl.h>
#include <math.h>
#include <string.h>
#include "ui.h"
#include "board.h"
#include "hw/haptic.h"
#include "net/link.h"

LV_FONT_DECLARE(font_num120);
LV_FONT_DECLARE(font_num76);
LV_FONT_DECLARE(font_num58);
LV_FONT_DECLARE(font_num40);

// ---------------------------------------------------------------- shared state
extern Game* G;
extern Settings* S;
extern lv_obj_t* root;           // the current screen's container (replaced by newRoot())
extern uint32_t lastDetentMs;    // when the knob last moved (fast turning = bigger steps)
extern Roster roster;            // saved player names

enum class Scr : uint8_t { Start, Multi, Joining, Setup, Game, Menu, History, Names, Keys, Seats, Wait, Dice };
extern Scr cur;

// ---------------------------------------------------------------- palette
extern const uint32_t PCOL[MAXP];
static const lv_color_t C_TXT = lv_color_hex(0xFFFFFF);
static const lv_color_t C_MUTED = lv_color_hex(0x8A8A8A);
static const lv_color_t C_FAINT = lv_color_hex(0x444444);
static const lv_color_t C_UP = lv_color_hex(0x4ADE80);
static const lv_color_t C_DOWN = lv_color_hex(0xFF6B6B);
static const lv_color_t C_OUT = lv_color_hex(0x2A2A2A);
static const lv_color_t C_ACCENT = lv_color_hex(0xF5A524);
inline lv_color_t pcol(int i) { return lv_color_hex(PCOL[i % MAXP]); }
inline lv_color_t pdim(int i) { return lv_color_mix(pcol(i), lv_color_black(), 96); }
inline lv_color_t pfaint(int i) { return lv_color_mix(pcol(i), lv_color_black(), 40); }

// ---------------------------------------------------------------- widgets (ui_widgets.cpp)
lv_obj_t* box(lv_obj_t* par);
lv_obj_t* label(lv_obj_t* par, const lv_font_t* f, lv_color_t c, int x, int y, const char* t = "");
void setText(lv_obj_t* l, const char* t);      // these only touch LVGL when something changed
void setColor(lv_obj_t* l, lv_color_t c);
void setFont(lv_obj_t* l, const lv_font_t* f);
lv_obj_t* arc(lv_obj_t* par, int size, int width, lv_color_t c, int a0, int a1);
lv_obj_t* roundBtn(lv_obj_t* par, int x, int y, int size, lv_color_t bg, const char* sym = nullptr);
lv_obj_t* overlay(int border, lv_color_t borderColor);   // full-screen black circle over the current screen
lv_color_t* psramCanvas(int w, int h, int count = 1);  // canvas pixels in PSRAM
void newRoot();
void backBtn();                                // after newRoot: show the back arrow at the left edge
bool backHit(int16_t x, int16_t y);            // a tap on it
void faceSeat(int player, int nPlayers = 0);   // after newRoot: turn this screen toward a player (0 = this game)
const lv_font_t* numFont(int v, bool big);
void battText(char* out, int n);               // battery symbol + percent (charging symbol on USB)
void cpyStr(char* d, const char* s, int n);
// Shorten text in place ("Maximilia..") until it is at most maxW pixels wide in font f. s must have room for 2 more.
void fitText(char* s, const lv_font_t* f, int maxW);

// Touch geometry: everything on a round screen is picked by angle from the centre.
float touchDist(int16_t x, int16_t y);                              // from the screen centre
float touchAngle(int16_t x, int16_t y);                             // LVGL degrees, 0 = 3 o'clock
int nearestAngle(float a, int n, float (*angleOf)(int k));          // index whose angle is closest to a
inline bool isBack(const GestEvt& e) { return e.g == Gest::Long || e.g == Gest::SwipeR; }

// ---------------------------------------------------------------- wheel list (menu / setup / history / names)
constexpr int WSLOTS = 5;
typedef void (*ItemFn)(int idx, char* out, int n);
typedef const lv_img_dsc_t* (*IconFn)(int i, uint32_t* tint);   // optional picture beside a row, and its colour
struct Wheel {
  lv_obj_t* lbl[WSLOTS];
  lv_obj_t* ico[WSLOTS] = {};
  IconFn icon = nullptr;
  lv_obj_t* pill;
  int idx = 0, count = 0;
  ItemFn item = nullptr;
};
void wheelBuild(Wheel& w, lv_obj_t* par, int count, ItemFn fn, int idx = 0);
void wheelSetIcons(Wheel& w, lv_obj_t* par, IconFn fn);
void wheelDraw(Wheel& w);
void wheelSetEditing(Wheel& w, bool on);
bool wheelMove(Wheel& w, int d);               // true if it moved
// A tap on a row above / below the highlighted one jumps there. True if the tap was on such a row (used up).
bool wheelTapRow(Wheel& w, int16_t y);

// ---------------------------------------------------------------- players & seats (ui_game.cpp)
enum class View : uint8_t { Arena, Solo };
struct GameView {
  View view = View::Arena;
  uint8_t field = F_LIFE;        // what the knob changes for the selected player
  uint32_t fieldTouchedMs = 0;
};
extern GameView gv;

bool mine(int i);                              // players this dial controls (all of them on a shared dial)
int firstMine();
void displayName(int i, char* out, int n);
float seatAngle(int i, int n);                 // LVGL degrees; this dial's own seat sits at the bottom
int seatFacing(int i);                         // degrees (0..359) to turn something so it reads upright from seat i
int pendingDelta(uint8_t pl, uint8_t field, uint32_t now);
void fmtDelta(char* b, int n, int d);
bool turnsOn();

void showGame();
void refreshGame(uint32_t now);
void selectPlayer(int i);
void setPendingRoll(bool on);                  // roll for first player when the game screen next opens
void startRoll();
void passTurn(uint32_t now);
void gameKnob(int d, uint32_t now);
void gamePointer(const GestEvt& e, uint32_t now);   // finger down / move / up on the game screen
void gameGesture(const GestEvt& e, uint32_t now);
void gameFollowTurn(uint32_t now);
void gameTick(uint32_t now);
void gameSync(uint8_t ev, uint32_t now);

// ---------------------------------------------------------------- counter ring (ui_ring.cpp)
void openRing(uint32_t now);
void closeRing();
bool ringOpen();
void ringForget();                             // the screen was rebuilt under it
void refreshRing(uint32_t now);
void ringGesture(const GestEvt& e, uint32_t now);

// ---------------------------------------------------------------- damage panel (ui_damage.cpp)
constexpr uint8_t TGT_ALL = 0xFF;              // damage panel target = all opponents
void openDamage(uint8_t att, uint8_t tgt, uint32_t now);
void closeDamage();
bool damageOpen();
void damageForget();
void refreshDamage();
void damageKnob(int d, uint32_t now);
void damagePointer(const GestEvt& e, uint32_t now);
void damageGesture(const GestEvt& e, uint32_t now);
bool damageTick(uint32_t now);                 // true if it closed itself

// ---------------------------------------------------------------- setup (ui_setup.cpp)
void setupInit();
void showSetup(int page);
void setupFinish();             // a new game is ready: host picks its seats, else the game
void setupNamesDone();          // seat names chosen: on to the next setup page
void setupNamesBack();          // backed out of naming: WHO'S PLAYING again
void setupKnob(int d, uint32_t now);
void setupGesture(const GestEvt& e, uint32_t now);

// ---------------------------------------------------------------- menu + history (ui_menu.cpp)
void showMenu(bool settingsOnly = false);
void showSettings(bool fromGame);
void showPlayAgain(uint32_t now);              // the in-game menu with "Play again?" already asked
void menuKnob(int d);
void menuGesture(const GestEvt& e, uint32_t now);
void historyKnob(int d);
void historyGesture(const GestEvt& e, uint32_t now);

// ---------------------------------------------------------------- names, keyboard, seats (ui_names.cpp)
enum KbMode : uint8_t { KB_PLAYER, KB_DIAL, KB_HOSTPIN, KB_JOINPIN, KB_ROSTER, KB_GROUP };
void showNames(uint8_t player);
// Name seats in turn (from a playgroup, if given) into names[], then setupNamesDone() (or setupNamesBack()).
void showNamesForSetup(int group, int players, char (*names)[PNAME_LEN], uint8_t mask = 0);   // mask: seats to name
void showNamesForJoin();
bool namingForSetup();            // the names screens are naming seats for setup
bool namingForJoin();
void namesRefresh();              // other dials' names changed: redraw the names list             // ...naming this joined dial's players for the host's new game
bool seatsBeforeGame();           // "This dial controls" is up on the way into a game          // joined dial, new game from the host: name this dial's players, then the game
void showRosterManager();
void showKeys(uint8_t mode, bool fromSettings = false);
void showJoinPin(const uint8_t* mac, const char* tableName);
void showSeats(bool thenGame = false);
void namesKnob(int d);
void namesGesture(const GestEvt& e, uint32_t now);
void keysKnob(int d);
void keysGesture(const GestEvt& e, uint32_t now);
void seatsKnob(int d);
void seatsGesture(const GestEvt& e, uint32_t now);

// ---------------------------------------------------------------- home, multi-dial, join (ui_home.cpp)
void showStart(bool resumeHl = false);   // resumeHl: highlight Resume (after a power-up with a saved game)
void showMulti();
void showLock();
void showJoining();
void startMode(uint8_t mode);
void homeKnob(int d);
void homeGesture(const GestEvt& e, uint32_t now);
void joinKnob(int d);
void joinGesture(const GestEvt& e, uint32_t now);
bool joinTick(uint32_t now);                   // true if it moved on to another screen
// Joined dial while the host sets up a new game (it decides which players each dial runs).
void showWaiting();
// Joined dial into the host's game: its players from the host (or as before); asks only if it has none there.
bool joinedHasSeats();
void joinedEnterGame(bool newGame);
void waitGesture(const GestEvt& e, uint32_t now);

// ---------------------------------------------------------------- dice roller (ui_dice.cpp)
void showDice(bool fromMenu);                  // Back returns to the in-game menu, or else home
void diceKnob(int d);
void diceGesture(const GestEvt& e, uint32_t now);
void diceTick(uint32_t now);
