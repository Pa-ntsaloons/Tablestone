#pragma once
#include <stdint.h>

void power_init();
void power_update();          // call ~every few seconds
uint16_t power_mv();          // filtered battery voltage
uint8_t power_pct();          // 0..100
bool power_external();        // likely on USB/charging (voltage above full-cell level)
