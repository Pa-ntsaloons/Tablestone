#include "link.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "app/storage.h"

static constexpr uint8_t CHANNEL = 6;
static constexpr uint8_t MAGIC = 0xD1, VER = 9;
static constexpr int MAXPEERS = 8;
enum : uint8_t { T_SNAP = 1, T_OP = 2, T_HELLO = 3, T_NAMES = 4, T_NAMEOP = 5, T_BEACON = 6, T_JOIN = 7, T_ACK = 8,
                 T_DIALS = 9, T_BYE = 10, T_RGROUPS = 11, T_RNAMES = 12, T_SEAT = 13 };
enum : uint8_t { ACK_BADPIN = 0, ACK_OK = 1, ACK_REJOIN = 2 };

constexpr int RPART = 8;   // saved names per roster message
#pragma pack(push, 1)
struct Hdr { uint8_t magic, ver, type, mask; uint16_t seq; };   // mask = sender's controlled players
struct PlayerC { int16_t life, poison; int16_t cmd[MAXP][2]; int16_t ctr[NCTR]; };
struct Snap {
  Hdr h;
  uint8_t preset, nPlayers, monarch, dayNight;
  int16_t start, step;
  uint16_t gameId;
  PlayerC p[MAXP];
  uint8_t owner[MAXP];
  uint8_t turn, first;          // shared turn: every dial points at the same player
  uint16_t turnNum, turnSecs;
  uint8_t timerCfg;
  uint8_t rollId, rollWinner;   // a new rollId = every dial spins the arrow onto rollWinner
  uint8_t busy;                 // 1 = the host is setting up a new game (this one is about to be replaced)
};
struct Names { Hdr h; uint16_t gameId; char name[MAXP][PNAME_LEN]; };
struct NameOp { Hdr h; uint8_t player; uint16_t opId; char name[PNAME_LEN]; };
struct Op { Hdr h; uint8_t player, field; int16_t delta; uint16_t opId; };
struct Beacon { Hdr h; uint8_t locked, preset, nPlayers; uint16_t gameId; char name[NAME_LEN]; };
struct Join { Hdr h; char pin[PIN_LEN]; char name[NAME_LEN]; };
struct Ack { Hdr h; uint8_t result; };
// busy: this joined dial is still choosing its players / names for game gameId (the host waits before the roll).
struct Hello { Hdr h; char name[NAME_LEN]; uint16_t gameId; uint8_t busy; };
// The host's saved names and playgroups, shared with joined dials (added to theirs): group names first, then
// the names RPART at a time with the playgroups each is in.
struct SeatMsg { Hdr h; uint8_t mask; };   // host -> one joined dial: the players it controls
struct RGroups { Hdr h; uint8_t groupCount; char name[GROUPS_N][PNAME_LEN]; };
struct RNames { Hdr h; uint8_t first, n; char name[RPART][PNAME_LEN]; uint8_t groups[RPART]; };
struct Dials { Hdr h; char name[1 + MAXPEERS][NAME_LEN]; };   // [0] = host, [1+k] = peer slot k
#pragma pack(pop)
static_assert(sizeof(Snap) <= ESP_NOW_MAX_DATA_LEN, "snapshot too big for one ESP-NOW frame");
static_assert(sizeof(Dials) <= ESP_NOW_MAX_DATA_LEN, "dials too big");

struct Rx { uint8_t mac[6]; uint8_t len; uint8_t data[ESP_NOW_MAX_DATA_LEN]; };
struct Peer {
  uint8_t mac[6]; uint32_t lastSeen; uint16_t lastOp; uint8_t mask; bool used;
  bool active;   // heard within PEER_GONE_MS; going false means it left
  uint16_t gameId; bool busy;   // what its last hello said: the game it has, and whether it's still choosing
  int16_t assigned;             // players the host gave it (-1 = its own choice); resent until its mask matches
  uint32_t lastSeatTx;
  char name[NAME_LEN];
};

static Game* G;
static uint8_t s_mode = LINK_OFF, s_seat = 0;
static char s_name[NAME_LEN] = "Dial";
static char s_pin[PIN_LEN] = "";
static uint8_t s_owner[MAXP];
static char s_dialNames[1 + MAXPEERS][NAME_LEN];
static bool s_running = false;
static QueueHandle_t s_q;
static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static uint16_t s_seq = 0, s_opId = 0;

// host state
static Peer s_peers[MAXPEERS];
static bool s_snapPending = false, s_namesPending = false, s_dialsPending = false;
static uint8_t s_rollId = 0, s_rollWinner = 0;   // host: last roll announced; joiner: last roll seen
static bool s_rollKnown = false;                 // joiner: has a snapshot told us the current rollId yet?
static bool s_busy = false;                      // host: setting up a new game; joiner: the host said so
static bool s_joinBusy = false;                  // joiner: still choosing its players / names
static Roster* s_roster = nullptr;               // this dial's saved names (shared by a host, merged by a joiner)
static int s_rosterTx = -1;                      // host: next roster message to send (-1 = none)
static uint32_t s_lastRosterTx = 0;
static char s_hostGroups[GROUPS_N][PNAME_LEN];   // joiner: the host's playgroup names, by its group number
static uint8_t s_hostGroupCount = 0;
// Broadcasts get no radio retries, so each change is sent again shortly after (a lost frame costs ~100 ms, not a
// whole heartbeat). The last repeat also lands after a joiner's own-change quiet window (JOIN_QUIET_MS).
static uint8_t s_snapRepeats = 0;
static constexpr uint32_t SNAP_REPEAT_MS[2] = {260, 90};   // indexed by repeats left - 1: +90 ms, then +260 ms
static constexpr uint32_t SNAP_HEARTBEAT_MS = 500;
static constexpr uint32_t JOIN_QUIET_MS = 200;
static uint32_t s_lastSnapTx = 0, s_lastNamesTx = 0, s_lastBeaconTx = 0, s_lastDialsTx = 0;

// join state
static uint8_t s_jstate = JS_IDLE;
static uint8_t s_host[6];
static char s_joinPin[PIN_LEN];
static char s_hostName[NAME_LEN];
static uint32_t s_lastSnapRx = 0, s_lastLocalOp = 0, s_lastHello = 0, s_lastJoinTx = 0;
static bool s_wasConnected = false;

// Dials that left the table, for a heads-up on this one (see link_take_left).
static constexpr uint32_t PEER_GONE_MS = 6000;   // a joined dial says hello every 2 s
static struct { char name[NAME_LEN]; bool bye; } s_left[4];
static int s_leftN = 0;

static void noteLeft(const char* name, bool bye) {
  if (!name[0] || !strcmp(name, s_name)) return;
  for (int i = 0; i < s_leftN; i++) if (!strcmp(s_left[i].name, name)) return;
  if (s_leftN == 4) { memmove(s_left, s_left + 1, sizeof s_left[0] * 3); s_leftN = 3; }
  strncpy(s_left[s_leftN].name, name, NAME_LEN - 1);
  s_left[s_leftN].name[NAME_LEN - 1] = 0;
  s_left[s_leftN++].bye = bye;
}
static TableInfo s_tables[6];

static void onRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
  if (len < (int)sizeof(Hdr) || len > ESP_NOW_MAX_DATA_LEN || data[0] != MAGIC || data[1] != VER) return;
  Rx r;
  memcpy(r.mac, info->src_addr, 6);
  r.len = len;
  memcpy(r.data, data, len);
  xQueueSend(s_q, &r, 0);
}

static void addPeer(const uint8_t* mac) {
  if (esp_now_is_peer_exist(mac)) return;
  esp_now_peer_info_t p = {};
  memcpy(p.peer_addr, mac, 6);
  p.channel = CHANNEL;
  p.ifidx = WIFI_IF_STA;
  esp_now_add_peer(&p);
}

static void hdr(Hdr& h, uint8_t type) { h.magic = MAGIC; h.ver = VER; h.type = type; h.mask = s_seat; h.seq = ++s_seq; }
static void cpyName(char* dst, const char* src) { strncpy(dst, src, NAME_LEN - 1); dst[NAME_LEN - 1] = 0; }

static void stop() {
  if (!s_running) return;
  esp_now_deinit();
  WiFi.mode(WIFI_OFF);
  s_running = false;
}

void link_set_identity(const char* dialName, const char* hostPin) {
  cpyName(s_name, dialName && dialName[0] ? dialName : "Dial");
  strncpy(s_pin, hostPin ? hostPin : "", PIN_LEN - 1);
  s_pin[PIN_LEN - 1] = 0;
  s_dialsPending = true;
}

static void sendBye() {
  if (!s_running) return;
  Hdr b;
  hdr(b, T_BYE);
  if (s_mode == LINK_HOST) esp_now_send(BCAST, (const uint8_t*)&b, sizeof b);
  else if (s_jstate == JS_JOINED) esp_now_send(s_host, (const uint8_t*)&b, sizeof b);
  else return;
  delay(15);   // let it go out before the radio stops
}

void link_begin(Game* g, uint8_t mode, uint8_t seat) {
  G = g;
  s_seat = seat;
  if (!s_q) s_q = xQueueCreate(16, sizeof(Rx));
  sendBye();
  stop();
  s_leftN = 0;
  s_wasConnected = false;
  s_busy = false;
  s_mode = mode;
  memset(s_peers, 0, sizeof s_peers);
  memset(s_owner, 0, sizeof s_owner);
  memset(s_dialNames, 0, sizeof s_dialNames);
  memset(s_tables, 0, sizeof s_tables);
  s_jstate = JS_IDLE;
  if (mode == LINK_OFF) return;
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);                 // lowest latency
  esp_wifi_set_channel(CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) { s_mode = LINK_OFF; return; }
  esp_now_register_recv_cb(onRecv);
  addPeer(BCAST);
  s_running = true;
  s_snapPending = s_namesPending = s_dialsPending = true;
  if (mode == LINK_JOIN) {
    JoinSaved js;
    if (storage_load_join(js)) {     // rejoin the remembered table automatically
      memcpy(s_host, js.mac, 6);
      memcpy(s_joinPin, js.pin, PIN_LEN);
      addPeer(s_host);
      s_jstate = JS_JOINING;
      s_lastJoinTx = 0;
    } else {
      s_jstate = JS_SCANNING;
    }
  }
}

void link_set_seat(uint8_t seat) { s_seat = seat; s_lastHello = 0; s_snapPending = true; }
uint8_t link_seat() { return s_seat; }

int link_dials(uint8_t* slots, int max) {
  int n = 0;
  if (s_mode != LINK_HOST) return 0;
  for (int k = 0; k < MAXPEERS && n < max; k++) if (s_peers[k].used && s_peers[k].active) slots[n++] = k;
  return n;
}

const char* link_dial_name(uint8_t slot) { return slot < MAXPEERS ? s_peers[slot].name : ""; }

void link_assign_seats(uint8_t slot, uint8_t mask) {
  if (s_mode != LINK_HOST || slot >= MAXPEERS || !s_peers[slot].used) return;
  s_peers[slot].assigned = mask;
  s_peers[slot].lastSeatTx = 0;
}
uint8_t link_mode() { return s_mode; }
uint8_t link_join_state() { return s_jstate; }
const char* link_host_name() { return s_hostName; }

// ------------------------------------------------------------------ host side
static void sendSnap(uint32_t now) {
  Snap s;
  hdr(s.h, T_SNAP);
  s.preset = G->s.preset; s.nPlayers = G->s.nPlayers; s.monarch = G->s.monarch; s.dayNight = G->s.dayNight;
  s.start = G->s.start; s.step = G->s.step; s.gameId = G->s.gameId;
  for (int i = 0; i < MAXP; i++) {
    const Player& p = G->s.p[i];
    s.p[i].life = p.life; s.p[i].poison = p.poison;
    memcpy(s.p[i].cmd, p.cmd, sizeof p.cmd);
    memcpy(s.p[i].ctr, p.ctr, sizeof p.ctr);
  }
  memcpy(s.owner, s_owner, sizeof s.owner);
  s.turn = G->s.turn; s.first = G->s.first; s.turnNum = G->s.turnNum; s.timerCfg = G->s.timerCfg;
  s.turnSecs = (uint16_t)(G->turnSecs() > 65535 ? 65535 : G->turnSecs());
  s.rollId = s_rollId; s.rollWinner = s_rollWinner;
  s.busy = s_busy;
  esp_now_send(BCAST, (const uint8_t*)&s, sizeof s);
  s_lastSnapTx = now;
  s_snapPending = false;
}

// Host: one roster message per call (0 = playgroup names, then the names RPART at a time).
static void sendRosterPart(uint32_t now) {
  s_lastRosterTx = now;
  if (!s_roster) { s_rosterTx = -1; return; }
  if (s_rosterTx == 0) {
    RGroups m;
    memset(&m, 0, sizeof m);
    hdr(m.h, T_RGROUPS);
    m.groupCount = s_roster->groupCount;
    memcpy(m.name, s_roster->groupNames, sizeof m.name);
    esp_now_send(BCAST, (const uint8_t*)&m, sizeof m);
    s_rosterTx = s_roster->count ? 1 : -1;
    return;
  }
  int first = (s_rosterTx - 1) * RPART;
  RNames m;
  memset(&m, 0, sizeof m);
  hdr(m.h, T_RNAMES);
  m.first = first;
  m.n = s_roster->count - first < RPART ? s_roster->count - first : RPART;
  for (int i = 0; i < m.n; i++) {
    memcpy(m.name[i], s_roster->names[first + i], PNAME_LEN);
    m.groups[i] = s_roster->groups[first + i];
  }
  esp_now_send(BCAST, (const uint8_t*)&m, sizeof m);
  s_rosterTx = first + RPART < s_roster->count ? s_rosterTx + 1 : -1;
}

// Joiner: add the host's names (and their playgroups, matched by name) to ours. Nothing is removed.
static void mergeRosterNames(const RNames* m) {
  if (!s_roster) return;
  Roster& r = *s_roster;
  bool changed = false;
  for (int k = 0; k < m->n && k < RPART; k++) {
    char nm[PNAME_LEN]; memcpy(nm, m->name[k], PNAME_LEN); nm[PNAME_LEN - 1] = 0;
    if (!nm[0]) continue;
    int at = -1;
    for (int i = 0; i < r.count; i++) if (!strcmp(r.names[i], nm)) at = i;
    if (at < 0) {
      if (r.count >= ROSTER_N) continue;
      at = r.count++;
      memcpy(r.names[at], nm, PNAME_LEN);
      r.groups[at] = 0;
      changed = true;
    }
    for (int hg = 0; hg < s_hostGroupCount; hg++) {
      if (!((m->groups[k] >> hg) & 1)) continue;
      int lg = -1;
      for (int g = 0; g < r.groupCount; g++) if (!strcmp(r.groupNames[g], s_hostGroups[hg])) lg = g;
      if (lg < 0) {
        if (r.groupCount >= GROUPS_N) continue;
        lg = r.groupCount++;
        memcpy(r.groupNames[lg], s_hostGroups[hg], PNAME_LEN);
        for (int i = 0; i < r.count; i++) r.groups[i] &= ~(1 << lg);
        changed = true;
      }
      if (!((r.groups[at] >> lg) & 1)) { r.groups[at] |= 1 << lg; changed = true; }
    }
  }
  if (changed) storage_save_roster(r);
}

static void sendNames(uint32_t now) {
  Names m;
  hdr(m.h, T_NAMES);
  m.gameId = G->s.gameId;
  for (int i = 0; i < MAXP; i++) memcpy(m.name[i], G->s.p[i].name, PNAME_LEN);
  esp_now_send(BCAST, (const uint8_t*)&m, sizeof m);
  s_lastNamesTx = now;
  s_namesPending = false;
}

static void sendBeacon(uint32_t now) {
  Beacon b;
  hdr(b.h, T_BEACON);
  b.locked = s_pin[0] != 0;
  b.preset = G->s.preset; b.nPlayers = G->s.nPlayers;
  b.gameId = G->s.magic == Game::MAGIC ? G->s.gameId : 0;
  cpyName(b.name, s_name);
  esp_now_send(BCAST, (const uint8_t*)&b, sizeof b);
  s_lastBeaconTx = now;
}

static void sendDials(uint32_t now) {
  Dials d;
  memset(&d, 0, sizeof d);
  hdr(d.h, T_DIALS);
  cpyName(d.name[0], s_name);
  for (int k = 0; k < MAXPEERS; k++) if (s_peers[k].used && s_peers[k].active) cpyName(d.name[1 + k], s_peers[k].name);
  memcpy(s_dialNames, d.name, sizeof s_dialNames);
  esp_now_send(BCAST, (const uint8_t*)&d, sizeof d);
  s_lastDialsTx = now;
  s_dialsPending = false;
}

static void sendAck(const uint8_t* mac, uint8_t result) {
  addPeer(mac);
  Ack a;
  hdr(a.h, T_ACK);
  a.result = result;
  esp_now_send(mac, (const uint8_t*)&a, sizeof a);
}

static Peer* findPeer(const uint8_t* mac) {
  for (auto& p : s_peers) if (p.used && !memcmp(p.mac, mac, 6)) return &p;
  return nullptr;
}

static Peer* admitPeer(const uint8_t* mac, uint32_t now) {
  Peer* p = findPeer(mac);
  if (p) return p;
  Peer* slot = nullptr;
  for (auto& q : s_peers) if (!q.used) { slot = &q; break; }
  if (!slot) {   // table full: reuse the dial silent the longest
    slot = &s_peers[0];
    for (auto& q : s_peers) if (q.lastSeen < slot->lastSeen) slot = &q;
  }
  memset(slot, 0, sizeof *slot);
  memcpy(slot->mac, mac, 6);
  slot->used = true;
  slot->active = true;
  slot->assigned = -1;
  slot->lastSeen = now;
  return slot;
}

// Host: recompute who controls which player from its own mask and recent peers' masks.
static void computeOwners(uint32_t now) {
  uint8_t o[MAXP] = {0};
  for (int i = 0; i < MAXP; i++) if (s_seat & (1 << i)) o[i] = 1;
  for (int k = 0; k < MAXPEERS; k++) {
    Peer& p = s_peers[k];
    bool here = p.used && now - p.lastSeen <= PEER_GONE_MS;
    if (p.active && !here) { noteLeft(p.name, false); s_dialsPending = true; }   // went quiet: out of range / off
    p.active = here;
    if (!here) continue;
    for (int i = 0; i < MAXP; i++) if ((p.mask & (1 << i)) && !o[i]) o[i] = 2 + k;
  }
  if (memcmp(o, s_owner, sizeof o)) { memcpy(s_owner, o, sizeof o); s_snapPending = true; }
}

static uint8_t hostHandle(const Rx& r, uint32_t now) {
  const Hdr* h = (const Hdr*)r.data;
  if (h->type == T_JOIN && r.len >= (int)sizeof(Join)) {
    const Join* j = (const Join*)r.data;
    char pin[PIN_LEN]; memcpy(pin, j->pin, PIN_LEN); pin[PIN_LEN - 1] = 0;
    if (s_pin[0] && strcmp(pin, s_pin)) { sendAck(r.mac, ACK_BADPIN); return 0; }
    Peer* p = admitPeer(r.mac, now);
    p->lastSeen = now;
    p->active = true;
    p->mask = h->mask;
    cpyName(p->name, j->name);
    sendAck(r.mac, ACK_OK);
    s_snapPending = s_namesPending = s_dialsPending = true;
    s_rosterTx = 0;   // share our saved names with it
    return LINK_CHANGED;
  }
  Peer* peer = findPeer(r.mac);
  if (h->type == T_BYE) {   // a joined dial left on purpose
    if (peer && peer->active) noteLeft(peer->name, true);
    if (peer) { peer->used = peer->active = false; s_dialsPending = true; }
    return LINK_CHANGED;
  }
  if (!peer) {   // not admitted (or host restarted): ask it to join again with its PIN
    if (h->type == T_HELLO || h->type == T_OP || h->type == T_NAMEOP) sendAck(r.mac, ACK_REJOIN);
    return 0;
  }
  peer->lastSeen = now;
  if (!peer->active) { peer->active = true; s_dialsPending = true; }   // back in range
  peer->mask = h->mask;
  if (h->type == T_HELLO && r.len >= (int)sizeof(Hello)) {
    const Hello* m = (const Hello*)r.data;
    char nm[NAME_LEN]; memcpy(nm, m->name, NAME_LEN); nm[NAME_LEN - 1] = 0;
    if (strcmp(nm, peer->name)) { cpyName(peer->name, nm); s_dialsPending = true; }
    peer->gameId = m->gameId;
    peer->busy = m->busy;
    return 0;
  }
  if (h->type == T_NAMEOP && r.len >= (int)sizeof(NameOp)) {
    const NameOp* o = (const NameOp*)r.data;
    if (o->opId == peer->lastOp || o->player >= MAXP) return 0;
    peer->lastOp = o->opId;
    char nm[PNAME_LEN]; memcpy(nm, o->name, PNAME_LEN); nm[PNAME_LEN - 1] = 0;
    G->setName(o->player, nm);
    s_namesPending = true;
    return LINK_CHANGED;
  }
  if (h->type != T_OP || r.len < (int)sizeof(Op)) return 0;
  const Op* o = (const Op*)r.data;
  if (o->opId == peer->lastOp) return 0;      // duplicate copy
  peer->lastOp = o->opId;
  if (o->field == F_MONARCH) G->setMonarchAbs(o->player, now);
  else if (o->field == F_DAYNIGHT) G->setDayNightAbs((uint8_t)o->delta, now);
  else if (o->field == F_TIMERCFG) { G->s.timerCfg = (uint8_t)o->delta; G->dirty = true; }
  else if (o->field == F_TURN) {   // delta: 1 = start with this player, 2 = pass, 3 = stop
    if (o->delta == 1) G->startTurns(o->player, now);
    else if (o->delta == 2) { if (G->s.turn == o->player) G->passTurn(now); }   // ignore stale double passes
    else if (o->delta == 3) G->stopTurns(now);
    else if (o->delta == 5) {   // a joined dial rolled for first player: announce it so every dial spins
      if (o->player < G->s.nPlayers) { s_rollId++; s_rollWinner = o->player; s_snapPending = true; return LINK_ROLL; }
      return 0;
    }
    else if (o->delta >= 16) G->setTurnAbs(o->player, (uint16_t)(o->delta - 16), G->s.first, now);   // undo on a joiner
  }
  else if (o->player < G->s.nPlayers) G->adjust(o->player, o->field, o->delta, now);
  s_snapPending = true;
  return LINK_CHANGED;
}

// ------------------------------------------------------------------ join side
static void sendJoin(uint32_t now) {
  Join j;
  memset(&j, 0, sizeof j);
  hdr(j.h, T_JOIN);
  memcpy(j.pin, s_joinPin, PIN_LEN);
  cpyName(j.name, s_name);
  esp_now_send(s_host, (const uint8_t*)&j, sizeof j);
  s_lastJoinTx = now;
}

void link_join(const uint8_t* mac, const char* pin) {
  if (s_mode != LINK_JOIN) return;
  memcpy(s_host, mac, 6);
  strncpy(s_joinPin, pin ? pin : "", PIN_LEN - 1);
  s_joinPin[PIN_LEN - 1] = 0;
  for (auto& t : s_tables) if (t.lastSeen && !memcmp(t.mac, mac, 6)) cpyName(s_hostName, t.name);
  addPeer(s_host);
  s_jstate = JS_JOINING;
  sendJoin(millis());
}

const char* link_join_pin() { return s_joinPin; }

void link_forget() {
  sendBye();
  storage_clear_join();
  if (s_mode == LINK_JOIN) s_jstate = JS_SCANNING;
}

int link_tables(TableInfo* out, int max) {
  int n = 0;
  uint32_t now = millis();
  for (auto& t : s_tables)
    if (t.lastSeen && now - t.lastSeen < 4000 && n < max) out[n++] = t;
  return n;
}

static void noteTable(const uint8_t* mac, const Beacon* b, uint32_t now) {
  TableInfo* slot = nullptr;
  for (auto& t : s_tables) if (t.lastSeen && !memcmp(t.mac, mac, 6)) slot = &t;
  if (!slot) for (auto& t : s_tables) if (!t.lastSeen || now - t.lastSeen > 4000) { slot = &t; break; }
  if (!slot) return;
  memcpy(slot->mac, mac, 6);
  cpyName(slot->name, b->name);
  slot->locked = b->locked;
  slot->preset = b->preset;
  slot->nPlayers = b->nPlayers;
  slot->lastSeen = now;
}

static uint8_t joinHandle(const Rx& r, uint32_t now) {
  const Hdr* h = (const Hdr*)r.data;
  if (h->type == T_BEACON && r.len >= (int)sizeof(Beacon)) {
    const Beacon* b = (const Beacon*)r.data;
    noteTable(r.mac, b, now);
    bool fromHost = !memcmp(s_host, r.mac, 6);
    if (fromHost) cpyName(s_hostName, b->name);
    if (fromHost && s_jstate == JS_JOINING && now - s_lastJoinTx > 800) sendJoin(now);
    // Our host went quiet and another dial is now hosting this same game (it took over): follow it.
    static uint32_t lastFollow = 0;
    bool hostQuiet = now - s_lastSnapRx > 4000;
    if (!fromHost && b->gameId && b->gameId == G->s.gameId && G->s.magic == Game::MAGIC && hostQuiet &&
        (s_jstate == JS_JOINED || s_jstate == JS_JOINING) && now - lastFollow > 3000) {
      lastFollow = now;
      memcpy(s_host, r.mac, 6);
      cpyName(s_hostName, b->name);
      addPeer(s_host);
      s_jstate = JS_JOINING;   // same PIN: whoever takes over keeps the table's PIN
      sendJoin(now);
    }
    return 0;
  }
  if (memcmp(s_host, r.mac, 6)) return 0;   // everything below must come from our table's host
  if (h->type == T_RGROUPS && r.len >= (int)sizeof(RGroups)) {
    const RGroups* m = (const RGroups*)r.data;
    s_hostGroupCount = m->groupCount <= GROUPS_N ? m->groupCount : 0;
    memcpy(s_hostGroups, m->name, sizeof s_hostGroups);
    for (auto& n : s_hostGroups) n[PNAME_LEN - 1] = 0;
    return 0;
  }
  if (h->type == T_RNAMES && r.len >= (int)sizeof(RNames)) { mergeRosterNames((const RNames*)r.data); return 0; }
  if (h->type == T_SEAT && r.len >= (int)sizeof(SeatMsg)) {   // the host decided which players we control
    uint8_t m = ((const SeatMsg*)r.data)->mask;
    s_lastHello = 0;   // our hello carries the new mask: that's the host's receipt
    if (m == s_seat) return 0;
    s_seat = m;
    return LINK_SEAT | LINK_CHANGED;
  }
  if (h->type == T_BYE) {   // the host stopped hosting
    if (s_jstate == JS_JOINED && s_wasConnected) noteLeft(s_hostName, true);
    s_wasConnected = false;
    s_lastSnapRx = 0;
    return LINK_CHANGED;
  }
  if (h->type == T_ACK && r.len >= (int)sizeof(Ack)) {
    uint8_t res = ((const Ack*)r.data)->result;
    if (res == ACK_OK) {
      if (s_jstate != JS_JOINED) {
        JoinSaved js;
        memcpy(js.mac, s_host, 6);
        memcpy(js.pin, s_joinPin, PIN_LEN);
        storage_save_join(js);
      }
      if (s_jstate != JS_JOINED) s_rollKnown = false;   // don't replay a roll that happened before we joined
      s_jstate = JS_JOINED;
      s_lastHello = 0;
    } else if (res == ACK_BADPIN) {
      s_jstate = JS_REJECTED;
      storage_clear_join();
    } else if (s_jstate == JS_JOINED) {
      s_jstate = JS_JOINING;   // host forgot us (restarted): join again with the saved PIN
      sendJoin(now);
    }
    return 0;
  }
  if (s_jstate != JS_JOINED) return 0;
  if (h->type == T_DIALS && r.len >= (int)sizeof(Dials)) {
    const Dials* d = (const Dials*)r.data;
    bool changed = memcmp(s_dialNames, d->name, sizeof s_dialNames) != 0;
    for (int k = 1; k <= MAXPEERS && changed; k++) {   // another joined dial dropped off the host's list
      const char* old = s_dialNames[k];
      if (!old[0]) continue;
      bool still = false;
      for (int j = 0; j <= MAXPEERS; j++) if (!strncmp(old, d->name[j], NAME_LEN - 1)) still = true;
      if (!still) noteLeft(old, false);
    }
    memcpy(s_dialNames, d->name, sizeof s_dialNames);
    for (auto& n : s_dialNames) n[NAME_LEN - 1] = 0;
    return changed ? LINK_CHANGED : 0;
  }
  if (h->type == T_NAMES && r.len >= (int)sizeof(Names)) {
    const Names* m = (const Names*)r.data;
    if (m->gameId != G->s.gameId) return 0;
    bool changed = false;
    for (int i = 0; i < MAXP; i++) {
      char nm[PNAME_LEN]; memcpy(nm, m->name[i], PNAME_LEN); nm[PNAME_LEN - 1] = 0;
      if (strcmp(nm, G->s.p[i].name)) { G->setName(i, nm); changed = true; }
    }
    return changed ? LINK_CHANGED : 0;
  }
  if (h->type != T_SNAP || r.len < (int)sizeof(Snap)) return 0;
  s_lastSnapRx = now;
  const Snap* s = (const Snap*)r.data;
  if (s->nPlayers < 1 || s->nPlayers > MAXP || s->preset >= PS_COUNT) return 0;
  uint8_t rollEv = 0;   // checked before the quiet window: a roll we asked for must never be skipped
  if (!s_rollKnown) { s_rollKnown = true; s_rollId = s->rollId; }
  else if (s->rollId != s_rollId) {
    s_rollId = s->rollId;
    if (s->rollWinner < s->nPlayers) { s_rollWinner = s->rollWinner; rollEv = LINK_ROLL; }
  }
  uint8_t busyEv = 0;
  if ((s->busy != 0) != s_busy) { s_busy = s->busy != 0; busyEv = LINK_CHANGED; }
  bool structural = s->gameId != G->s.gameId || s->nPlayers != G->s.nPlayers || s->preset != G->s.preset ||
                    G->s.magic != Game::MAGIC;
  if (structural) {
    G->newGame(s->preset, s->nPlayers, s->start);
    G->s.gameId = s->gameId;
    s_joinBusy = s_seat != 0;   // we'll ask for our players' names now (see ui); the UI says when that's done
    s_lastHello = 0;   // tell the host straight away that we have its new game (it waits for us before the roll)
  } else if (now - s_lastLocalOp < JOIN_QUIET_MS) {
    return rollEv | busyEv;   // our own change is still in flight; the next snapshot will include it
  }
  bool ownersChanged = memcmp(s_owner, s->owner, sizeof s_owner) != 0;
  memcpy(s_owner, s->owner, sizeof s_owner);
  bool changed = structural || ownersChanged || G->s.monarch != s->monarch || G->s.dayNight != s->dayNight ||
                 G->s.step != s->step || G->s.turn != s->turn || G->s.turnNum != s->turnNum ||
                 G->s.timerCfg != s->timerCfg;
  G->s.timerCfg = s->timerCfg;
  if (G->s.turn != s->turn || G->s.turnNum != s->turnNum || G->s.first != s->first)
    G->setTurnAbs(s->turn, s->turnNum, s->first, now);
  if (s->turn != NOBODY) G->s.turnStart = G->s.elapsed - s->turnSecs;   // host's turn clock
  G->s.monarch = s->monarch; G->s.dayNight = s->dayNight; G->s.step = s->step; G->s.start = s->start;
  for (int i = 0; i < MAXP; i++) {
    Player& p = G->s.p[i];
    const PlayerC& c = s->p[i];
    if (p.life != c.life || p.poison != c.poison || memcmp(p.cmd, c.cmd, sizeof p.cmd) || memcmp(p.ctr, c.ctr, sizeof p.ctr)) {
      p.life = c.life; p.poison = c.poison;
      memcpy(p.cmd, c.cmd, sizeof p.cmd);
      memcpy(p.ctr, c.ctr, sizeof p.ctr);
      changed = true;
    }
  }
  if (changed) G->dirty = true;
  return (changed ? LINK_CHANGED : 0) | (structural ? LINK_STRUCTURAL : 0) | rollEv | busyEv;
}

static void sendOp(uint8_t player, uint8_t field, int16_t delta) {
  if (s_jstate != JS_JOINED) return;
  Op o;
  hdr(o.h, T_OP);
  o.player = player; o.field = field; o.delta = delta; o.opId = ++s_opId;
  // Unicast has MAC-level retries; a second copy covers the rare total loss. Host de-duplicates by opId.
  esp_now_send(s_host, (const uint8_t*)&o, sizeof o);
  esp_now_send(s_host, (const uint8_t*)&o, sizeof o);
}

// ------------------------------------------------------------------ shared entry points
void link_local_change(uint8_t player, uint8_t field, int16_t delta, uint32_t now) {
  if (s_mode == LINK_HOST) s_snapPending = true;
  else if (s_mode == LINK_JOIN) { s_lastLocalOp = now; sendOp(player, field, delta); }
}

void link_local_turn(uint8_t player, int16_t kind, uint32_t now) {
  if (s_mode == LINK_HOST) { s_snapPending = true; return; }
  if (s_mode != LINK_JOIN) return;
  s_lastLocalOp = now;
  sendOp(player, F_TURN, kind);
}

void link_local_abs(uint8_t field, uint8_t value, uint32_t now) { link_local_change(value, field, value, now); }

void link_new_game() { if (s_mode == LINK_HOST) { s_snapPending = true; s_namesPending = true; } }

void link_local_name(uint8_t player) {
  if (s_mode == LINK_HOST) s_namesPending = true;
  else if (s_mode == LINK_JOIN && s_jstate == JS_JOINED) {
    NameOp o;
    hdr(o.h, T_NAMEOP);
    o.player = player; o.opId = ++s_opId;
    memcpy(o.name, G->s.p[player].name, PNAME_LEN);
    esp_now_send(s_host, (const uint8_t*)&o, sizeof o);
    esp_now_send(s_host, (const uint8_t*)&o, sizeof o);
  }
}

uint8_t link_owner(uint8_t i) { return (s_mode == LINK_OFF || i >= MAXP) ? 0 : s_owner[i]; }

const char* link_owner_name(uint8_t i) {
  uint8_t o = link_owner(i);
  if (!o || o > 1 + MAXPEERS) return nullptr;
  const char* n = s_dialNames[o - 1];
  return n[0] ? n : nullptr;
}

uint8_t link_poll(uint32_t now) {
  if (!s_running) return 0;
  uint8_t ev = 0;
  Rx r;
  while (xQueueReceive(s_q, &r, 0) == pdTRUE)
    ev |= s_mode == LINK_HOST ? hostHandle(r, now) : joinHandle(r, now);

  if (s_mode == LINK_HOST) {
    computeOwners(now);
    if (now - s_lastBeaconTx >= 1000) sendBeacon(now);
    if (G->s.magic != Game::MAGIC) return ev;
    if ((s_dialsPending || now - s_lastDialsTx >= 3000) && now - s_lastSnapTx >= 10) sendDials(now);
    for (auto& p : s_peers) {   // players given to a joined dial: resend until its hellos show it took them
      if (p.assigned >= 0 && p.mask == p.assigned) p.assigned = -1;   // taken: it may change them itself later
      if (p.used && p.active && p.assigned >= 0 && now - p.lastSeatTx >= 150) {
        SeatMsg m;
        hdr(m.h, T_SEAT);
        m.mask = (uint8_t)p.assigned;
        esp_now_send(p.mac, (const uint8_t*)&m, sizeof m);
        p.lastSeatTx = now;
      }
    }
    if (s_rosterTx < 0 && link_peers() && now - s_lastRosterTx >= 20000) s_rosterTx = 0;   // now and then
    if (s_rosterTx >= 0 && now - s_lastRosterTx >= 15 && now - s_lastSnapTx >= 10) sendRosterPart(now);
    if (s_snapPending && now - s_lastSnapTx >= 20) { sendSnap(now); s_snapRepeats = 2; }
    else if (s_snapRepeats && now - s_lastSnapTx >= SNAP_REPEAT_MS[s_snapRepeats - 1]) { sendSnap(now); s_snapRepeats--; }
    else if (now - s_lastSnapTx >= SNAP_HEARTBEAT_MS) sendSnap(now);
    // Names after the snapshot: a joined dial ignores names for a game it hasn't got yet.
    else if ((s_namesPending || now - s_lastNamesTx >= 2000) && now - s_lastSnapTx >= 10) sendNames(now);
    return ev;
  }
  bool c = link_connected();   // our host went quiet (switched off, out of range)
  if (s_wasConnected && !c && s_jstate == JS_JOINED) noteLeft(s_hostName, false);
  s_wasConnected = c;
  if (s_jstate == JS_JOINED && (s_lastHello == 0 || now - s_lastHello >= 2000)) {
    s_lastHello = now;
    Hello m;
    hdr(m.h, T_HELLO);
    cpyName(m.name, s_name);
    m.gameId = G->s.gameId;
    m.busy = s_joinBusy;
    esp_now_send(s_host, (const uint8_t*)&m, sizeof m);
  } else if (s_jstate == JS_JOINING && now - s_lastJoinTx > 1500) {
    sendJoin(now);   // keep knocking until the host answers (it may be out of range or still booting)
  }
  return ev;
}

bool link_connected() {
  if (s_mode == LINK_HOST) return true;
  return s_mode == LINK_JOIN && s_jstate == JS_JOINED && millis() - s_lastSnapRx < 3500;
}

int link_peers() {
  int n = 0;
  uint32_t now = millis();
  for (auto& p : s_peers) if (p.used && now - p.lastSeen < 6000) n++;
  return n;
}

void link_status(char* out, int n) {
  if (s_mode == LINK_OFF) snprintf(out, n, "Off");
  else if (s_mode == LINK_HOST) snprintf(out, n, "Host%s (%d joined)", s_pin[0] ? " PIN" : "", link_peers());
  else if (s_jstate == JS_JOINED) snprintf(out, n, "%s", link_connected() ? s_hostName : "Host lost");
  else snprintf(out, n, "Not joined");
}

bool link_roll(uint8_t winner) {
  if (s_mode == LINK_HOST) { s_rollId++; s_rollWinner = winner; s_snapPending = true; return true; }
  if (s_mode == LINK_JOIN && link_connected()) { s_lastLocalOp = 0; sendOp(winner, F_TURN, 5); return false; }
  return true;   // single dial (or not connected): just spin here
}

uint8_t link_roll_winner() { return s_rollWinner; }

void link_set_roster(Roster* r) { s_roster = r; }
void link_roster_changed() { if (s_mode == LINK_HOST) s_rosterTx = 0; }

void link_set_busy(bool busy) {
  if (s_mode == LINK_JOIN) {   // still choosing players / names: the host holds the roll
    if (busy != s_joinBusy) { s_joinBusy = busy; s_lastHello = 0; }
    return;
  }
  if (s_mode != LINK_HOST || busy == s_busy) return;
  s_busy = busy;
  s_snapPending = true;
}

bool link_table_ready() {
  if (s_mode != LINK_HOST) return true;
  for (auto& p : s_peers)
    if (p.used && p.active && (p.gameId != G->s.gameId || p.busy)) return false;
  return true;
}

bool link_host_busy() { return s_mode == LINK_JOIN && link_connected() && s_busy; }

bool link_take_left(char* name, int n, bool* bye) {
  if (!s_leftN) return false;
  snprintf(name, n, "%s", s_left[0].name);
  if (bye) *bye = s_left[0].bye;
  memmove(s_left, s_left + 1, sizeof s_left[0] * (s_leftN - 1));
  s_leftN--;
  return true;
}
