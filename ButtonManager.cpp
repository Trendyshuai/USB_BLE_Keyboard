#include "ButtonManager.h"

#include <Arduino.h>

#include "Config.h"

void ButtonManager::begin() {
  // 按键为低电平按下；若上电时已按住，则忽略到首次松开，避免误触发操作。
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  _rawPressed = digitalRead(BUTTON_PIN) == LOW;
  _stablePressed = _rawPressed;
  _ignoreUntilRelease = _rawPressed;
  _pressActive = false;
  _resetFired = false;
  _slotClearFeedbackFired = false;
  _activity = false;
  _rawChangedAtMs = millis();
}

ButtonEvent ButtonManager::update(uint8_t currentSlot, uint32_t nowMs) {
  const bool rawPressed = digitalRead(BUTTON_PIN) == LOW;
  if (rawPressed != _rawPressed) {
    _rawPressed = rawPressed;
    _rawChangedAtMs = nowMs;
  }

  // 输入稳定达到消抖时间后才记录按下/松开，并在按下瞬间锁定操作槽位。
  ButtonEvent event{ButtonEventType::None, 0};
  if (rawPressed != _stablePressed && static_cast<uint32_t>(nowMs - _rawChangedAtMs) >= BUTTON_DEBOUNCE_MS) {
    _stablePressed = rawPressed;
    _activity = true;

    if (rawPressed) {
      _pressActive = true;
      _pressStartedAtMs = nowMs;
      _pressSlot = currentSlot;
      _resetFired = false;
      _slotClearFeedbackFired = false;
    } else if (_ignoreUntilRelease) {
      _ignoreUntilRelease = false;
      _pressActive = false;
    } else if (_pressActive) {
      const uint32_t heldMs = _rawChangedAtMs - _pressStartedAtMs;
      _pressActive = false;
      if (!_resetFired) {
        if (heldMs > BUTTON_RESET_HOLD_MS) {
          event = {ButtonEventType::ResetAll, _pressSlot};
        } else if (heldMs >= BUTTON_LONG_PRESS_MS) {
          event = {ButtonEventType::LongPress, _pressSlot};
        } else {
          event = {ButtonEventType::ShortPress, _pressSlot};
        }
      }
    }
  }

  // 长按时提前提示清除；超过全清阈值则立即触发，防止松开事件重复执行。
  if (rawPressed && _pressActive && _stablePressed && !_resetFired) {
    const uint32_t heldMs = nowMs - _pressStartedAtMs;
    if (heldMs > BUTTON_RESET_HOLD_MS) {
      _resetFired = true;
      return {ButtonEventType::ResetAll, _pressSlot};
    }
    if (!_slotClearFeedbackFired && heldMs >= BUTTON_LONG_PRESS_MS) {
      _slotClearFeedbackFired = true;
      return {ButtonEventType::SlotClearFeedback, _pressSlot};
    }
  }

  return event;
}

bool ButtonManager::consumeActivity() {
  const bool activity = _activity;
  _activity = false;
  return activity;
}
