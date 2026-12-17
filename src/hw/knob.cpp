// Rotary knob on two switch lines. Each detent pulls one line low briefly (A = CW, B = CCW).
// Sampled at 1 kHz from an esp_timer; a detent counts on the rising edge after >= MIN_LOW ms low.
#include "knob.h"
#include <Arduino.h>
#include <atomic>
#include "esp_timer.h"
#include "board.h"

static constexpr uint8_t MIN_LOW = 2;
static std::atomic<int> s_delta{0};
static uint8_t s_lowA = 0, s_lowB = 0;
static esp_timer_handle_t s_timer;

static inline void sample(int pin, uint8_t& low, int dir) {
  if (digitalRead(pin) == LOW) {
    if (low < 255) low++;
  } else {
    if (low >= MIN_LOW) s_delta.fetch_add(dir, std::memory_order_relaxed);
    low = 0;
  }
}

static void tick(void*) {
  sample(PIN_ENC_A, s_lowA, +1);
  sample(PIN_ENC_B, s_lowB, -1);
}

void knob_init() {
  pinMode(PIN_ENC_A, INPUT_PULLUP);
  pinMode(PIN_ENC_B, INPUT_PULLUP);
  esp_timer_create_args_t a = {};
  a.callback = tick;
  a.name = "knob";
  a.dispatch_method = ESP_TIMER_TASK;
  esp_timer_create(&a, &s_timer);
  esp_timer_start_periodic(s_timer, 1000);
}

int knob_take() { return s_delta.exchange(0, std::memory_order_relaxed); }
