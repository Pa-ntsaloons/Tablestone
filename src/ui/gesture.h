#pragma once
#include <stdint.h>

// Drag: finger is scrolling a list; x = +1 (finger moved up one row) or -1 (down). Only in drag mode.
// Move: finger moving (x,y = now, ex,ey = where it started). Up: released without any other gesture.
enum class Gest : uint8_t { None, Down, Tap, Long, SwipeL, SwipeR, SwipeU, SwipeD, Drag, Move, Up };
struct GestEvt { Gest g; int16_t x, y; int16_t ex = 0, ey = 0; };   // ex/ey: where a swipe ended

// Feed raw touch samples (~every 10 ms); returns at most one gesture per call.
class Gestures {
 public:
  GestEvt update(bool pressed, int16_t x, int16_t y, uint32_t now);
  // In drag mode vertical finger movement scrolls (Drag events) instead of producing up/down swipes.
  void setDragMode(bool on) { dragMode_ = on; }
 private:
  bool dragMode_ = false, dragging_ = false;
  int16_t dragAnchorY_ = 0, mvx_ = 0, mvy_ = 0;
  bool down_ = false, longFired_ = false, moved_ = false;
  uint8_t upCount_ = 0;
  int16_t sx_ = 0, sy_ = 0, lx_ = 0, ly_ = 0;
  uint32_t t0_ = 0;
};
