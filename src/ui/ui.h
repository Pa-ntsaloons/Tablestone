#pragma once
#include <stdint.h>
#include "app/game.h"
#include "app/storage.h"
#include "ui/gesture.h"

void ui_init(Game* g, Settings* s, bool haveGame);
void ui_knob(int detents, uint32_t now);
void ui_gesture(const GestEvt& e, uint32_t now);
void ui_tick(uint32_t now);
void ui_apply_brightness();
bool ui_wants_drag();                            // list/value screens scroll by finger
void ui_sync(uint8_t linkEvents, uint32_t now);   // after link_poll()

extern bool g_settingsDirty;
