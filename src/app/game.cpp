#include "game.h"
#include <string.h>
#include <stdio.h>
#include <esp_random.h>

// name, main label, start, step, fastStep, min, max, flags, counters
const PresetDef PRESETS[PS_COUNT] = {
  {"60-Card MTG",    "LIFE", 20,   1,   5,  -999, 9999, PF_POISON | PF_MONARCH,          {"Energy", "Exp", "Rad", nullptr}},
  {"Commander",      "LIFE", 40,   1,   5,  -999, 9999, PF_POISON | PF_CMD | PF_MONARCH, {"Energy", "Exp", "Rad", "Tax"}},
  {"Yu-Gi-Oh!",      "LP",   8000, 50,  500, 0,   30000, 0,                              {nullptr, nullptr, nullptr, nullptr}},
  {"Lorcana",        "LORE", 0,    1,   1,   0,     20, PF_COUNTUP,                     {nullptr, nullptr, nullptr, nullptr}},
  {"Riftbound",      "PTS",  0,    1,   1,   0,      8, PF_COUNTUP,                     {"XP", "Conquer", "Hold", "Ability"}},
  {"Flesh & Blood",  "LIFE", 40,   1,   5,   0,    999, 0,                              {"Action", "Res", nullptr, nullptr}},
  {"Star Wars U.",   "HP",   30,   1,   5,   0,    999, 0,                              {"Resource", nullptr, nullptr, nullptr}},
  {"Sorcery",        "LIFE", 20,   1,   5,   0,    999, 0,                              {"Earth", "Water", "Fire", "Air"}},
  {"Palworld",       "HP",   10,   1,   2,   0,    999, 0,                              {"Chips", nullptr, nullptr, nullptr}},
  {"One Piece",      "LIFE", 5,    1,   1,   0,     99, 0,                              {"DON!!", nullptr, nullptr, nullptr}},
  {"Custom",         "LIFE", 20,   1,   5,  -999, 30000, PF_POISON,                     {"A", "B", "C", nullptr}},
};

void Game::newGame(uint8_t preset, uint8_t players, int16_t start) {
  char names[MAXP][PNAME_LEN];                 // the same people usually play again: keep seat names
  for (int i = 0; i < MAXP; i++) memcpy(names[i], s.magic == MAGIC ? s.p[i].name : "", s.magic == MAGIC ? PNAME_LEN : 1);
  memset(&s, 0, sizeof(s));
  for (int i = 0; i < MAXP; i++) { memcpy(s.p[i].name, names[i], PNAME_LEN); s.p[i].name[PNAME_LEN - 1] = 0; }
  s.magic = MAGIC;
  s.preset = preset < PS_COUNT ? preset : PS_MTG20;
  s.nPlayers = players < 1 ? 1 : players > MAXP ? MAXP : players;
  s.start = start;
  s.step = PRESETS[s.preset].step;
  s.monarch = NOBODY;
  s.turn = s.first = NOBODY;
  s.gameId = (uint16_t)(esp_random() | 1);
  for (int i = 0; i < MAXP; i++) s.p[i].life = start;
  sealed_ = true;
  dirty = true;
}

int16_t* Game::ref(uint8_t pl, uint8_t f) {
  if (pl >= MAXP) return nullptr;
  Player& p = s.p[pl];
  if (f == F_LIFE) return &p.life;
  if (f == F_POISON) return &p.poison;
  if (f >= F_CMD0 && f < F_CMD0 + MAXP * 2) return &p.cmd[(f - F_CMD0) / 2][(f - F_CMD0) % 2];
  if (f >= F_CTR0 && f < F_CTR0 + NCTR) return &p.ctr[f - F_CTR0];
  return nullptr;
}

int16_t Game::get(uint8_t pl, uint8_t f) const { return const_cast<Game*>(this)->ref(pl, f) ? *const_cast<Game*>(this)->ref(pl, f) : 0; }

static int16_t clampi(int32_t v, int32_t lo, int32_t hi) { return (int16_t)(v < lo ? lo : v > hi ? hi : v); }

void Game::apply(uint8_t pl, uint8_t f, int16_t d) {
  int16_t* r = ref(pl, f);
  if (!r) return;
  *r += d;
  // Commander damage is also life loss.
  if (f >= F_CMD0 && f < F_CMD0 + MAXP * 2) s.p[pl].life -= d;
  dirty = true;
}

void Game::push(uint8_t pl, uint8_t f, int16_t d) {
  uint16_t idx = (s.logHead + s.logCount) % LOG_N;
  if (s.logCount < LOG_N) s.logCount++;
  else s.logHead = (s.logHead + 1) % LOG_N;
  Event& e = s.log[idx];
  e.t = s.elapsed; e.player = pl; e.field = f; e.delta = d; e.after = get(pl, f);
}

const Event* Game::eventAt(int age) const {
  if (age < 0 || age >= s.logCount) return nullptr;
  return &s.log[(s.logHead + s.logCount - 1 - age) % LOG_N];
}
const Event* Game::lastEvent() const { return eventAt(0); }

int16_t Game::adjust(uint8_t pl, uint8_t f, int16_t delta, uint32_t nowMs) {
  int16_t* r = ref(pl, f);
  if (!r || delta == 0) return 0;
  const PresetDef& P = preset();
  int32_t lo = 0, hi = 9999;
  if (f == F_LIFE) { lo = P.minV; hi = P.maxV; }
  else if (f == F_POISON) { hi = 99; }
  else if (f >= F_CMD0 && f < F_CMD0 + MAXP * 2) { hi = 99; }
  else if (f >= F_CTR0) { lo = -99; hi = 999; }
  int16_t nv = clampi((int32_t)*r + delta, lo, hi);
  int16_t applied = nv - *r;
  if (!applied) return 0;
  apply(pl, f, applied);

  Event* last = s.logCount ? &s.log[(s.logHead + s.logCount - 1) % LOG_N] : nullptr;
  if (last && !sealed_ && last->player == pl && last->field == f && nowMs - lastMs_ < MERGE_MS) {
    last->delta += applied;
    last->after = *r;
    if (last->delta == 0) {  // spun back to where we started: drop the entry
      s.logCount--;
      sealed_ = true;
    }
  } else {
    push(pl, f, applied);
    sealed_ = false;
  }
  lastMs_ = nowMs;
  return applied;
}

bool Game::undo() {
  if (!s.logCount) return false;
  Event& e = s.log[(s.logHead + s.logCount - 1) % LOG_N];
  if (e.field == F_MONARCH) s.monarch = (uint8_t)e.delta;
  else if (e.field == F_DAYNIGHT) s.dayNight = (uint8_t)e.delta;
  else if (e.field == F_TURN) {
    s.turn = (uint8_t)e.delta;
    s.turnNum = (uint16_t)e.after;
    if (s.turn == NOBODY) s.first = NOBODY;
    s.turnStart = s.elapsed;
  }
  else apply(e.player, e.field, -e.delta);
  s.logCount--;
  sealed_ = true;
  dirty = true;
  return true;
}

void Game::setMonarch(uint8_t who, uint32_t nowMs) {
  uint8_t prev = s.monarch;
  s.monarch = (prev == who) ? NOBODY : who;
  push(s.monarch == NOBODY ? who : s.monarch, F_MONARCH, prev);
  sealed_ = true; lastMs_ = nowMs; dirty = true;
}

void Game::cycleDayNight(uint32_t nowMs) {
  uint8_t prev = s.dayNight;
  s.dayNight = prev == 1 ? 2 : 1;
  push(0, F_DAYNIGHT, prev);
  sealed_ = true; lastMs_ = nowMs; dirty = true;
}

bool Game::isOut(uint8_t i) const {
  const PresetDef& P = preset();
  const Player& p = s.p[i];
  if (P.flags & PF_COUNTUP) return false;
  if (p.life <= 0) return true;
  if ((P.flags & PF_POISON) && p.poison >= 10) return true;
  if (P.flags & PF_CMD)
    for (int j = 0; j < MAXP; j++)
      if (p.cmd[j][0] >= 21 || p.cmd[j][1] >= 21) return true;
  return false;
}

bool Game::isWinner(uint8_t i) const {
  const PresetDef& P = preset();
  return (P.flags & PF_COUNTUP) && s.p[i].life >= P.maxV;
}

uint8_t Game::nextField(uint8_t i, uint8_t f) const {
  const PresetDef& P = preset();
  // Build the ordered cycle for this player.
  uint8_t list[2 + MAXP * 2 + NCTR];
  int n = 0;
  list[n++] = F_LIFE;
  if (P.flags & PF_POISON) list[n++] = F_POISON;
  if (P.flags & PF_CMD)
    for (int j = 0; j < s.nPlayers; j++) {
      if (j == i) continue;
      list[n++] = F_CMD0 + j * 2;
      list[n++] = F_CMD0 + j * 2 + 1;   // partner
    }
  for (int k = 0; k < NCTR; k++)
    if (P.ctr[k]) list[n++] = F_CTR0 + k;
  for (int k = 0; k < n; k++)
    if (list[k] == f) return list[(k + 1) % n];
  return F_LIFE;
}

void Game::fieldName(uint8_t f, char* out, int n) const {
  const PresetDef& P = preset();
  if (f == F_LIFE) snprintf(out, n, "%s", P.mainLabel);
  else if (f == F_POISON) snprintf(out, n, "POISON");
  else if (f >= F_CMD0 && f < F_CMD0 + MAXP * 2) {
    int src = (f - F_CMD0) / 2, partner = (f - F_CMD0) % 2;
    snprintf(out, n, partner ? "CMD P%d  (B)" : "CMD P%d", src + 1);
  } else if (f >= F_CTR0 && f < F_CTR0 + NCTR && P.ctr[f - F_CTR0]) snprintf(out, n, "%s", P.ctr[f - F_CTR0]);
  else if (f == F_MONARCH) snprintf(out, n, "MONARCH");
  else if (f == F_DAYNIGHT) snprintf(out, n, "DAY/NIGHT");
  else if (f == F_TURN) snprintf(out, n, "TURN");
  else snprintf(out, n, "?");
}

uint8_t Game::nextAlive(uint8_t from) const {
  for (int k = 1; k <= s.nPlayers; k++) {
    uint8_t j = (from + k) % s.nPlayers;
    if (!isOut(j)) return j;
  }
  return from;
}

static void pushTurn(Game& g, uint8_t prev, uint16_t prevNum) {
  g.s.turnStart = g.s.elapsed;
  uint16_t idx = (g.s.logHead + g.s.logCount) % LOG_N;
  if (g.s.logCount < LOG_N) g.s.logCount++;
  else g.s.logHead = (g.s.logHead + 1) % LOG_N;
  Event& e = g.s.log[idx];
  e.t = g.s.elapsed; e.player = g.s.turn == NOBODY ? 0 : g.s.turn; e.field = F_TURN; e.delta = prev; e.after = prevNum;
  g.dirty = true;
}

void Game::startTurns(uint8_t who, uint32_t nowMs) {
  if (who >= s.nPlayers) return;
  uint8_t prev = s.turn; uint16_t prevNum = s.turnNum;
  s.turn = s.first = who;
  s.turnNum = 1;
  pushTurn(*this, prev, prevNum);
  sealed_ = true; lastMs_ = nowMs;
}

void Game::passTurn(uint32_t nowMs) {
  if (s.turn == NOBODY) return;
  uint8_t prev = s.turn; uint16_t prevNum = s.turnNum;
  uint8_t nx = nextAlive(s.turn);
  // A new round starts when play reaches (or passes) the first player again.
  bool wrapped = false;
  for (uint8_t j = (s.turn + 1) % s.nPlayers;; j = (j + 1) % s.nPlayers) {
    if (j == s.first) wrapped = true;
    if (j == nx) break;
  }
  s.turn = nx;
  if (wrapped) s.turnNum++;
  pushTurn(*this, prev, prevNum);
  sealed_ = true; lastMs_ = nowMs;
}

void Game::setTurnAbs(uint8_t who, uint16_t num, uint8_t first, uint32_t nowMs) {
  if (who != NOBODY && who >= s.nPlayers) return;
  if (who == s.turn && num == s.turnNum && first == s.first) return;
  uint8_t prev = s.turn; uint16_t prevNum = s.turnNum;
  s.turn = who; s.turnNum = num; s.first = first;
  pushTurn(*this, prev, prevNum);
  sealed_ = true; lastMs_ = nowMs;
}

void Game::stopTurns(uint32_t nowMs) {
  if (s.turn == NOBODY) return;
  uint8_t prev = s.turn; uint16_t prevNum = s.turnNum;
  s.turn = s.first = NOBODY;
  pushTurn(*this, prev, prevNum);
  sealed_ = true; lastMs_ = nowMs;
}

void Game::setMonarchAbs(uint8_t who, uint32_t nowMs) {
  if (who != NOBODY && who >= s.nPlayers) return;
  if (s.monarch == who) return;
  uint8_t prev = s.monarch;
  s.monarch = who;
  push(who == NOBODY ? (prev == NOBODY ? 0 : prev) : who, F_MONARCH, prev);
  sealed_ = true; lastMs_ = nowMs; dirty = true;
}

void Game::setDayNightAbs(uint8_t v, uint32_t nowMs) {
  if (v > 2 || s.dayNight == v) return;
  uint8_t prev = s.dayNight;
  s.dayNight = v;
  push(0, F_DAYNIGHT, prev);
  sealed_ = true; lastMs_ = nowMs; dirty = true;
}

void Game::setName(uint8_t player, const char* name) {
  if (player >= MAXP) return;
  strncpy(s.p[player].name, name ? name : "", PNAME_LEN - 1);
  s.p[player].name[PNAME_LEN - 1] = 0;
  dirty = true;
}
