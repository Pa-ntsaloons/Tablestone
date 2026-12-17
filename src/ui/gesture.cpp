#include "gesture.h"
#include <stdlib.h>

static constexpr int SWIPE_PX = 55;
static constexpr int MOVE_PX = 18;
static constexpr uint32_t LONG_MS = 550;
static constexpr int DRAG_ROW_PX = 40;

GestEvt Gestures::update(bool pressed, int16_t x, int16_t y, uint32_t now) {
  if (pressed) {
    upCount_ = 0;
    if (!down_) {
      down_ = true; longFired_ = false; moved_ = false; dragging_ = false;
      dragAnchorY_ = y;
      sx_ = lx_ = x; sy_ = ly_ = y; t0_ = now;
      return {Gest::Down, x, y};
    }
    lx_ = x; ly_ = y;
    if (abs(x - sx_) > MOVE_PX || abs(y - sy_) > MOVE_PX) moved_ = true;
    if (dragMode_ && !longFired_) {
      if (!dragging_ && abs(y - sy_) > MOVE_PX && abs(y - sy_) >= abs(x - sx_)) dragging_ = true;
      if (dragging_ && abs(y - dragAnchorY_) >= DRAG_ROW_PX) {
        int dir = y < dragAnchorY_ ? 1 : -1;            // finger up -> next item
        dragAnchorY_ += dir > 0 ? -DRAG_ROW_PX : DRAG_ROW_PX;
        return {Gest::Drag, (int16_t)dir, y};
      }
    }
    if (!dragMode_ && moved_ && !longFired_ && (abs(x - mvx_) >= 4 || abs(y - mvy_) >= 4)) {
      mvx_ = x; mvy_ = y;
      return {Gest::Move, x, y, sx_, sy_};
    }
    if (!moved_ && !longFired_ && now - t0_ >= LONG_MS) {
      longFired_ = true;
      return {Gest::Long, sx_, sy_};
    }
    return {Gest::None, 0, 0};
  }
  if (!down_) return {Gest::None, 0, 0};
  if (++upCount_ < 2) return {Gest::None, 0, 0};   // tolerate one dropped sample
  down_ = false;
  if (longFired_ || dragging_) return {Gest::Up, lx_, ly_};
  int dx = lx_ - sx_, dy = ly_ - sy_;
  if (abs(dx) >= SWIPE_PX || abs(dy) >= SWIPE_PX) {
    if (abs(dx) > abs(dy)) return {dx < 0 ? Gest::SwipeL : Gest::SwipeR, sx_, sy_, lx_, ly_};
    return {dy < 0 ? Gest::SwipeU : Gest::SwipeD, sx_, sy_, lx_, ly_};
  }
  if (moved_) return {Gest::Up, lx_, ly_};
  return {Gest::Tap, sx_, sy_};
}
