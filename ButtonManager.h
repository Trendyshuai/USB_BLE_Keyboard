#pragma once

#include <stdint.h>

enum class ButtonEventType {
  None,
  ShortPress,
  SlotClearFeedback,
  LongPress,
  ResetAll
};

struct ButtonEvent {
  ButtonEventType type;
  uint8_t slot;
};

class ButtonManager {
public:
  void begin();
  ButtonEvent update(uint8_t currentSlot, uint32_t nowMs);
  bool consumeActivity();

private:
  bool _rawPressed = false;
  bool _stablePressed = false;
  bool _ignoreUntilRelease = false;
  bool _pressActive = false;
  bool _resetFired = false;
  bool _slotClearFeedbackFired = false;
  bool _activity = false;
  uint32_t _rawChangedAtMs = 0;
  uint32_t _pressStartedAtMs = 0;
  uint8_t _pressSlot = 0;
};
