// Drag-to-damage panel: drag from one colour to another in the all-players view (or into the centre for
// everyone). Effects combine the way the rules do (Magic): e.g. an infect commander with lifelink and
// double strike. Holding or tapping an effect shows its name and rule.
#include "ui_internal.h"

LV_IMG_DECLARE(ico_cmd);
LV_IMG_DECLARE(ico_infect);
LV_IMG_DECLARE(ico_toxic);
LV_IMG_DECLARE(ico_lifelink);
LV_IMG_DECLARE(ico_double);
LV_IMG_DECLARE(ico_lose);
LV_IMG_DECLARE(ico_drain);

enum : uint8_t { DM_CMD, DM_INFECT, DM_TOXIC, DM_LINK, DM_DOUBLE, DM_LOSS, DM_NITEMS };
enum : uint8_t { LOSS_OFF, LOSS_LOSE, LOSS_DRAIN };
enum { DM_HIT_OK = 100, DM_HIT_CANCEL = 101 };   // dmHit results besides 0..n-1 (effect buttons) and -1
constexpr int DM_R = 140, DM_BTN = 52;
constexpr uint32_t DM_IDLE_MS = 15000;           // closes itself when left alone

static struct {
  lv_obj_t* ov = nullptr;
  uint8_t att, tgt;
  uint8_t cmd;        // 0 off, 1 commander, 2 second (partner) commander
  bool infect, lifelink, dbl;
  uint8_t toxic;      // toxic / poisonous N: 0..3
  uint8_t loss;       // LOSS_*: life loss instead of damage
  int amt;
  uint8_t item[DM_NITEMS];
  lv_obj_t* btn[DM_NITEMS];
  lv_obj_t* ico[DM_NITEMS];
  lv_obj_t* badge[DM_NITEMS];
  int n;
  lv_obj_t *title, *val, *kind, *sub, *ok, *cancel;
  int tip = -1;       // item index whose name is showing
  uint32_t tipUntil;  // 0 = while the finger is down
  uint32_t touched;
} dm;

bool damageOpen() { return dm.ov != nullptr; }
void damageForget() { dm.ov = nullptr; }

static float dmAngle(int k) { return 90.0f + (k - (dm.n - 1) / 2.0f) * 30.0f; }   // fan along the bottom
static bool dmIsDamage() { return dm.loss == LOSS_OFF; }
static bool dmEnabled(uint8_t it) { return it == DM_LOSS || dmIsDamage(); }   // the others only modify damage

static const char* dmName(uint8_t it) {
  switch (it) {
    case DM_CMD: return dm.cmd == 2 ? "Commander damage (2nd commander)" : "Commander damage";
    case DM_INFECT: return "Infect";
    case DM_TOXIC: return "Toxic / Poisonous";
    case DM_LINK: return "Lifelink";
    case DM_DOUBLE: return "Double strike";
    default: return dm.loss == LOSS_DRAIN ? "Drain" : dm.loss == LOSS_LOSE ? "Lose life" : "Lose life / Drain";
  }
}

static const char* dmRule(uint8_t it) {
  switch (it) {
    case DM_CMD: return "21 from one commander loses. Tap again for a partner";
    case DM_INFECT: return "deals poison counters instead of life loss";
    case DM_TOXIC: return "combat damage also gives N poison. Tap: 1, 2, 3, off";
    case DM_LINK: return "attacker gains life equal to damage dealt";
    case DM_DOUBLE: return "deals combat damage twice";
    default: return dm.loss == LOSS_DRAIN ? "target loses life, attacker gains it" : "not damage: no lifelink or commander";
  }
}

static const lv_img_dsc_t* dmIcon(uint8_t it) {
  switch (it) {
    case DM_CMD: return &ico_cmd;
    case DM_INFECT: return &ico_infect;
    case DM_TOXIC: return &ico_toxic;
    case DM_LINK: return &ico_lifelink;
    case DM_DOUBLE: return &ico_double;
    default: return dm.loss == LOSS_DRAIN ? &ico_drain : &ico_lose;
  }
}

static bool dmOn(uint8_t it) {
  switch (it) {
    case DM_CMD: return dm.cmd;
    case DM_INFECT: return dm.infect;
    case DM_TOXIC: return dm.toxic;
    case DM_LINK: return dm.lifelink;
    case DM_DOUBLE: return dm.dbl;
    default: return dm.loss;
  }
}

// What one hit does to one target, and to the attacker.
struct DmgResult { int life, poison, cmd, gain; };
static DmgResult dmCompute() {
  DmgResult r = {0, 0, 0, 0};
  if (!dmIsDamage()) {
    r.life = -dm.amt;
    if (dm.loss == LOSS_DRAIN) r.gain = dm.amt;
    return r;
  }
  int strikes = dm.dbl ? 2 : 1, dealt = dm.amt * strikes;
  if (dm.infect) r.poison += dealt; else r.life -= dealt;
  if (dm.cmd) r.cmd = dealt;                        // commander damage counts even with infect
  if (dm.toxic && dm.amt > 0) r.poison += dm.toxic * strikes;
  if (dm.lifelink) r.gain = dealt;                  // lifelink works with infect too
  return r;
}

static void dmShowTip(int k, uint32_t until) {
  dm.tip = k;
  dm.tipUntil = until;
}

void refreshDamage() {
  char b[96], na[PNAME_LEN + 8], nt[PNAME_LEN + 8];
  displayName(dm.att, na, sizeof na);
  if (dm.tgt == TGT_ALL) snprintf(nt, sizeof nt, "EVERYONE"); else displayName(dm.tgt, nt, sizeof nt);
  // Long names: smaller letters, then trim the longer name ("Maximilia..") until the line fits the top of the circle.
  constexpr int TITLE_W = 220;
  const lv_font_t* tf = &lv_font_montserrat_20;
  auto width = [&]() {
    char plain[64];
    snprintf(plain, sizeof plain, "%s  " LV_SYMBOL_RIGHT "  %s", na, nt);
    lv_point_t sz;
    lv_txt_get_size(&sz, plain, tf, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int)sz.x;
  };
  if (width() > TITLE_W) tf = &lv_font_montserrat_14;
  for (int guard = 0; width() > TITLE_W && guard < 2 * PNAME_LEN; guard++) {
    char* s = strlen(na) >= strlen(nt) ? na : nt;
    int len = strlen(s);
    if (len >= 2 && !strcmp(s + len - 2, "..")) len -= 2;   // drop the old ".." first
    if (len <= 1) break;
    len--;                                                    // one letter fewer, and no space before the ".."
    while (len > 1 && s[len - 1] == ' ') len--;
    s[len] = 0;
    strcat(s, "..");
  }
  setFont(dm.title, tf);
  snprintf(b, sizeof b, "#%06lX %s#  " LV_SYMBOL_RIGHT "  #%06lX %s#", (unsigned long)PCOL[dm.att], na,
           dm.tgt == TGT_ALL ? 0xFFFFFFUL : (unsigned long)PCOL[dm.tgt], nt);
  setText(dm.title, b);
  snprintf(b, sizeof b, "%d", dm.amt);
  setText(dm.val, b);

  // Which kind of hit this is, in words.
  if (!dmIsDamage()) snprintf(b, sizeof b, dm.loss == LOSS_DRAIN ? "DRAIN" : "LIFE LOSS");
  else snprintf(b, sizeof b, "%s%s%s", dm.dbl ? "DOUBLE STRIKE " : "", dm.cmd ? "COMMANDER " : "",
                dm.infect ? "INFECT DAMAGE" : "DAMAGE");
  setText(dm.kind, b);

  if (dm.tip >= 0) {   // an effect's name and rule
    uint8_t it = dm.item[dm.tip];
    snprintf(b, sizeof b, "#FFFFFF %s#\n%s", dmName(it), dmRule(it));
    setColor(dm.sub, C_MUTED);
  } else {             // what the hit will do
    DmgResult r = dmCompute();
    int l = snprintf(b, sizeof b, "%s", dm.tgt == TGT_ALL ? "each: " : "");
    if (r.life) l += snprintf(b + l, sizeof b - l, "%d life  ", r.life);
    if (r.poison) l += snprintf(b + l, sizeof b - l, "+%d poison  ", r.poison);
    if (r.cmd) l += snprintf(b + l, sizeof b - l, "+%d cmd%s", r.cmd, dm.cmd == 2 ? " B" : "");
    if (r.gain) snprintf(b + l, sizeof b - l, "\n#%06lX %s +%d life#", (unsigned long)PCOL[dm.att], na, r.gain);
    setColor(dm.sub, C_ACCENT);
  }
  setText(dm.sub, b);

  for (int k = 0; k < dm.n; k++) {
    uint8_t it = dm.item[k];
    bool en = dmEnabled(it), on = dmOn(it) && en;
    lv_color_t bc = on ? C_TXT : k == dm.tip ? C_ACCENT : lv_color_hex(0x444444);
    lv_obj_set_style_border_color(dm.btn[k], bc, 0);
    lv_obj_set_style_bg_color(dm.btn[k], on ? (it == DM_CMD ? pcol(dm.att) : lv_color_hex(0x7A3FD0)) : lv_color_hex(0x202020), 0);
    lv_obj_set_style_opa(dm.btn[k], en ? LV_OPA_COVER : LV_OPA_30, 0);
    lv_obj_set_style_img_recolor(dm.ico[k], on ? C_TXT : lv_color_hex(0xA0A0A0), 0);
    if (it == DM_LOSS) lv_img_set_src(dm.ico[k], dmIcon(it));
    const char* bt = "";
    char nb[4];
    if (it == DM_CMD && dm.cmd == 2) bt = "B";
    if (it == DM_TOXIC && dm.toxic) { snprintf(nb, sizeof nb, "%d", dm.toxic); bt = nb; }
    if (it == DM_DOUBLE && dm.dbl) bt = "x2";
    setText(dm.badge[k], bt);
    if (bt[0]) lv_obj_clear_flag(dm.badge[k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(dm.badge[k], LV_OBJ_FLAG_HIDDEN);
  }
}

void closeDamage() {
  if (!dm.ov) return;
  lv_obj_del(dm.ov);
  dm.ov = nullptr;
}

void openDamage(uint8_t att, uint8_t tgt, uint32_t now) {
  const PresetDef& P = G->preset();
  dm.att = att; dm.tgt = tgt;
  dm.cmd = 0; dm.infect = dm.lifelink = dm.dbl = false; dm.toxic = 0; dm.loss = LOSS_OFF;
  dm.amt = G->s.step > 1 ? G->s.step * 10 : 1;
  dm.touched = now;
  dm.tip = -1;
  dm.n = 0;
  bool magic = P.flags & PF_POISON;              // Magic-style games get the full keyword set
  if (P.flags & PF_CMD) dm.item[dm.n++] = DM_CMD;
  if (magic) { dm.item[dm.n++] = DM_INFECT; dm.item[dm.n++] = DM_TOXIC; }
  dm.item[dm.n++] = DM_LINK;
  if (magic) dm.item[dm.n++] = DM_DOUBLE;
  dm.item[dm.n++] = DM_LOSS;

  dm.ov = overlay(8, tgt == TGT_ALL ? C_TXT : pcol(tgt));
  for (int k = 0; k < dm.n; k++) {
    float a = dmAngle(k) * DEG_TO_RAD;
    lv_obj_t* b = roundBtn(dm.ov, (int)lroundf(DM_R * cosf(a)), (int)lroundf(DM_R * sinf(a)), DM_BTN, lv_color_hex(0x202020));
    lv_obj_set_style_border_width(b, 3, 0);
    lv_obj_t* im = lv_img_create(b);
    lv_img_set_src(im, dmIcon(dm.item[k]));
    lv_obj_set_style_img_recolor_opa(im, LV_OPA_COVER, 0);
    lv_obj_set_style_img_recolor(im, C_TXT, 0);
    lv_obj_center(im);
    lv_obj_t* bd = label(b, &lv_font_montserrat_14, lv_color_black(), 17, -17, "");   // little count badge
    lv_obj_set_style_bg_opa(bd, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bd, lv_color_hex(0xFFC940), 0);
    lv_obj_set_style_radius(bd, 6, 0);
    lv_obj_set_style_pad_hor(bd, 3, 0);
    dm.btn[k] = b; dm.ico[k] = im; dm.badge[k] = bd;
  }
  dm.cancel = roundBtn(dm.ov, -128, -40, 54, lv_color_hex(0x5A1E1E), LV_SYMBOL_CLOSE);
  dm.ok = roundBtn(dm.ov, 128, -40, 54, lv_color_hex(0x1F7A3A), LV_SYMBOL_OK);
  dm.title = label(dm.ov, &lv_font_montserrat_20, C_TXT, 0, -130);
  lv_label_set_recolor(dm.title, true);
  dm.kind = label(dm.ov, &lv_font_montserrat_14, C_MUTED, 0, -102);
  dm.val = label(dm.ov, &font_num76, C_TXT, 0, -48);
  dm.sub = label(dm.ov, &lv_font_montserrat_14, C_ACCENT, 0, 12);
  lv_label_set_recolor(dm.sub, true);
  lv_obj_set_width(dm.sub, 200);
  lv_obj_set_style_text_align(dm.sub, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(dm.sub, LV_LABEL_LONG_WRAP);
  refreshDamage();
}

static void applyChange(uint8_t pl, uint8_t field, int16_t delta, uint32_t now) {
  G->seal();
  int a = G->adjust(pl, field, delta, now);
  if (a) link_local_change(pl, field, a, now);
  G->seal();
}

static void applyDamage(uint32_t now) {
  bool newlyOut = false;
  int hits = 0;
  DmgResult r = dmCompute();
  for (int t = 0; t < G->s.nPlayers; t++) {
    if (dm.tgt == TGT_ALL ? (t == dm.att || G->isOut(t)) : t != dm.tgt) continue;
    bool wasOut = G->isOut(t);
    if (r.cmd) {
      applyChange(t, F_CMD0 + dm.att * 2 + (dm.cmd == 2), r.cmd, now);   // also costs that much life...
      if (dm.infect) applyChange(t, F_LIFE, r.cmd, now);                // ...unless it was infect damage
    }
    if (r.life && !(r.cmd && !dm.infect)) applyChange(t, F_LIFE, r.life, now);
    if (r.poison) applyChange(t, F_POISON, r.poison, now);
    if (!wasOut && G->isOut(t)) newlyOut = true;
    hits++;
  }
  if (r.gain && hits) applyChange(dm.att, F_LIFE, r.gain * hits, now);   // gains what was dealt / drained in total
  haptic(newlyOut ? Buzz::Alert : Buzz::Long);
  closeDamage();
}

void damageKnob(int d, uint32_t now) {
  int step = (dm.infect && dmIsDamage()) ? 1 : (G->s.step > 1 ? G->s.step : 1);
  if (step > 1 && now - lastDetentMs < 45) step *= 10;
  int v = dm.amt + d * step;
  if (v < 1) v = 1;
  if (v > 9999) v = 9999;
  if (v == dm.amt) { haptic(Buzz::Edge); return; }
  dm.amt = v;
  dm.touched = now;
  if (dm.tip >= 0 && dm.tipUntil) dm.tip = -1;
  haptic(Buzz::Tick);
  refreshDamage();
}

static int dmHit(int16_t x, int16_t y) {
  auto near = [&](lv_obj_t* o, int r) {
    lv_area_t a; lv_obj_get_coords(o, &a);
    int cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
  };
  if (near(dm.ok, 40)) return DM_HIT_OK;
  if (near(dm.cancel, 40)) return DM_HIT_CANCEL;
  for (int k = 0; k < dm.n; k++) if (near(dm.btn[k], 34)) return k;
  return -1;
}

// Finger down on an effect shows its name until the finger lifts (then a moment longer).
void damagePointer(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Down) {
    int h = dmHit(e.x, e.y);
    if (h >= 0 && h < dm.n) { dmShowTip(h, 0); refreshDamage(); }
  } else if (e.g == Gest::Up) {
    if (dm.tip >= 0 && !dm.tipUntil) dm.tipUntil = now + 1500;
  }
}

static void damageTap(int16_t x, int16_t y, uint32_t now) {
  dm.touched = now;
  int h = dmHit(x, y);
  if (h == DM_HIT_OK) { applyDamage(now); return; }
  if (h == DM_HIT_CANCEL) { haptic(Buzz::Press); closeDamage(); return; }
  if (h < 0) { haptic(Buzz::Edge); return; }
  uint8_t it = dm.item[h];
  if (!dmEnabled(it)) { haptic(Buzz::Edge); dmShowTip(h, now + 2000); refreshDamage(); return; }
  haptic(Buzz::Press);
  switch (it) {
    case DM_CMD: dm.cmd = (dm.cmd + 1) % 3; break;
    case DM_INFECT: dm.infect = !dm.infect; break;
    case DM_TOXIC: dm.toxic = (dm.toxic + 1) % 4; break;
    case DM_LINK: dm.lifelink = !dm.lifelink; break;
    case DM_DOUBLE: dm.dbl = !dm.dbl; break;
    case DM_LOSS: dm.loss = (dm.loss + 1) % 3; break;
  }
  dmShowTip(h, now + 1800);
  refreshDamage();
}

void damageGesture(const GestEvt& e, uint32_t now) {
  if (e.g == Gest::Tap) damageTap(e.x, e.y, now);
  else if (e.g == Gest::Long) { if (dmHit(e.x, e.y) < 0) { haptic(Buzz::Press); closeDamage(); } }   // holding an icon shows its name
  else if (e.g == Gest::SwipeR) { haptic(Buzz::Press); closeDamage(); }
}

bool damageTick(uint32_t now) {
  if (!dm.ov) return false;
  if (dm.tip >= 0 && dm.tipUntil && (int32_t)(now - dm.tipUntil) > 0) { dm.tip = -1; refreshDamage(); }
  if (now - dm.touched > DM_IDLE_MS) { closeDamage(); return true; }
  return false;
}
