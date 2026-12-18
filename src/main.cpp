// Tablestone â€” fast standalone life tracker for the Waveshare ESP32-S3 Knob Touch LCD 1.8.
#include <Arduino.h>
#include <Wire.h>
#include <lvgl.h>
#include "board.h"
#include "hw/display.h"
#include "hw/touch.h"
#include "hw/haptic.h"
#include "hw/knob.h"
#include "hw/power.h"
#include "app/game.h"
#include "app/storage.h"
#include "ui/ui.h"
#include "ui/gesture.h"
#include "net/link.h"

static Game game;
static Settings settings;
static Gestures gestures;
static bool s_dispOk, s_touchOk, s_hapOk, s_verbose;
static uint32_t s_bootMs;

static void printStatus() {
  Serial.printf("Tablestone boot=%lums display=%d touch=%d haptic=%d bat=%umV (%u%%) psram=%u heap=%u game=%s players=%u link=%u seat=%u\n",
                (unsigned long)s_bootMs, s_dispOk, s_touchOk, s_hapOk, power_mv(), power_pct(), ESP.getPsramSize(),
                ESP.getFreeHeap(), game.s.magic == Game::MAGIC ? PRESETS[game.s.preset].name : "-", game.s.nPlayers, settings.linkMode, settings.seatMask);
  {
    char ls[48];
    link_status(ls, sizeof ls);
    Serial.printf("  link: %s  joinState=%u connected=%d gameId=%u pin=%s name=%s\n", ls, link_join_state(), link_connected(),
                  game.s.gameId, settings.hostPin[0] ? settings.hostPin : "none", settings.dialName);
  }
  for (int i = 0; i < game.s.nPlayers && game.s.magic == Game::MAGIC; i++)
    Serial.printf("  P%d life=%d poison=%d\n", i + 1, game.s.p[i].life, game.s.p[i].poison);
}

// Two short words, at most 11 characters: "Swift Otter".
static void randomDialName(char* out) {
  static const char* A[] = {"Swift", "Amber", "Brave", "Calm", "Misty", "Noble", "Quiet", "Rapid",
                            "Rusty", "Sunny", "Wild", "Witty", "Lucky", "Frost", "Ruby", "Jade"};
  static const char* N[] = {"Otter", "Fox", "Raven", "Lynx", "Heron", "Wolf", "Owl", "Hare", "Moth", "Newt",
                            "Bison", "Crane", "Viper", "Panda", "Koala", "Gecko", "Yak", "Seal", "Crow", "Toad"};
  snprintf(out, NAME_LEN, "%s %s", A[esp_random() % 16], N[esp_random() % 20]);
}

static void defaultSettings(Settings& s) {
  memset(&s, 0, sizeof s);
  s.brightness = 80;
  s.haptics = 2;
  s.dimMinutes = 5;
  s.faceText = 1;
  s.lastPreset = PS_CMDR;
  s.lastPlayers = 4;
  s.lastStart = PRESETS[PS_CMDR].start;
}

// Serial debug console: s=status v=verbose p=screenshot +/-=knob T=tap L=long </>/U/D=swipes tX,Y=tap at
static void handleSerial(char c, uint32_t now) {
  switch (c) {
    case 's': printStatus(); break;
    case 'z': {   // haptic test: report the setting and driver status, then buzz
      Serial.printf("haptics setting=%u driver=%d status=0x%02X\n", settings.haptics, s_hapOk, haptic_status());
      haptic(Buzz::Alert);
      break;
    }
    case 'v': s_verbose = !s_verbose; Serial.printf("verbose=%d\n", s_verbose); break;
    case '+': ui_knob(1, now); break;
    case '-': ui_knob(-1, now); break;
    case 'T': ui_gesture({Gest::Tap, LCD_W / 2, LCD_H / 2}, now); break;
    case 'L': ui_gesture({Gest::Long, LCD_W / 2, LCD_H / 2}, now); break;
    case '<': ui_gesture({Gest::SwipeL, LCD_W / 2, LCD_H / 2}, now); break;
    case '>': ui_gesture({Gest::SwipeR, LCD_W / 2, LCD_H / 2}, now); break;
    case 'U': ui_gesture({Gest::SwipeU, LCD_W / 2, LCD_H / 2}, now); break;
    case 'D': ui_gesture({Gest::SwipeD, LCD_W / 2, LCD_H / 2}, now); break;
    case 't': {
      int x = Serial.parseInt(), y = Serial.parseInt();
      ui_gesture({Gest::Tap, (int16_t)x, (int16_t)y}, now);
      break;
    }
    case 'd': {   // dX,Y,X2,Y2: drag from one point to another (arena damage arrow)
      int x = Serial.parseInt(), y = Serial.parseInt(), x2 = Serial.parseInt(), y2 = Serial.parseInt();
      int dx = x2 - x, dy = y2 - y;
      Gest g = abs(dx) > abs(dy) ? (dx < 0 ? Gest::SwipeL : Gest::SwipeR) : (dy < 0 ? Gest::SwipeU : Gest::SwipeD);
      ui_gesture({g, (int16_t)x, (int16_t)y, (int16_t)x2, (int16_t)y2}, now);
      break;
    }
    case 'h': {   // hX,Y: finger down and held at a point (shows hold tips)
      int x = Serial.parseInt(), y = Serial.parseInt();
      ui_gesture({Gest::Down, (int16_t)x, (int16_t)y}, now);
      break;
    }
    case 'p': {
      auto* fb = (uint16_t*)heap_caps_malloc(LCD_W * LCD_H * 2, MALLOC_CAP_SPIRAM);
      if (!fb) { Serial.println("ERR nomem"); break; }
      memset(fb, 0, LCD_W * LCD_H * 2);
      display_capture(fb);
      Serial.printf("IMG %d %d\n", LCD_W, LCD_H);
      Serial.write((uint8_t*)fb, LCD_W * LCD_H * 2);
      Serial.flush();
      heap_caps_free(fb);
      break;
    }
  }
}

void setup() {
  Serial.begin(115200);
  uint32_t t0 = millis();

  storage_init();
  if (!storage_load_settings(settings)) defaultSettings(settings);
  if (settings.turnLimit > 30) settings.turnLimit = 0;   // older settings: byte was padding
  if (settings.hideTimer > 1) settings.hideTimer = 0;
  if (!settings.dialName[0]) { randomDialName(settings.dialName); storage_save_settings(settings); }
  bool haveGame = storage_load_game(game.s);
  if (!haveGame) memset(&game.s, 0, sizeof game.s);
  game.dirty = false;

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_HZ);
  bool touchOk = touch_init();
  bool hapOk = haptic_init();
  haptic_set_level(settings.haptics);
  knob_init();
  power_init();

  link_set_identity(settings.dialName, settings.hostPin);
  link_begin(&game, settings.linkMode, settings.seatMask);
  bool dispOk = display_init();
  ui_init(&game, &settings, haveGame);
  lv_refr_now(nullptr);          // draw the first frame before lighting the backlight
  ui_apply_brightness();

  s_dispOk = dispOk; s_touchOk = touchOk; s_hapOk = hapOk;
  s_bootMs = millis() - t0;
  printStatus();
}

void loop() {
  static uint32_t lastTouch = 0, lastPower = 0, dirtySince = 0;
  uint32_t now = millis();

  while (Serial.available()) handleSerial(Serial.read(), now);

  int d = knob_take();
  if (d) {
    if (s_verbose) Serial.printf("knob %+d\n", d);
    ui_knob(d, now);
  }

  if (now - lastTouch >= 10) {
    lastTouch = now;
    int16_t x = 0, y = 0;
    bool down = touch_read(x, y);
    if (down) display_touch_map(x, y);
    gestures.setDragMode(ui_wants_drag());
    GestEvt e = gestures.update(down, x, y, now);
    if (e.g != Gest::None) {
      if (s_verbose) Serial.printf("gesture %d at %d,%d\n", (int)e.g, e.x, e.y);
      ui_gesture(e, now);
    }
  }

  if (now - lastPower >= 5000) { lastPower = now; power_update(); }

  if (uint8_t ev = link_poll(now)) ui_sync(ev, now);

  ui_tick(now);
  lv_timer_handler();

  // Persist: game 1.5 s after the first unsaved change (batches rapid spins), settings likewise.
  if (game.dirty || g_settingsDirty) {
    if (!dirtySince) dirtySince = now;
    else if (now - dirtySince > 1500) {
      if (game.dirty) { storage_save_game(game.s); game.dirty = false; }
      if (g_settingsDirty) { storage_save_settings(settings); g_settingsDirty = false; }
      dirtySince = 0;
    }
  }
  delay(1);
}
