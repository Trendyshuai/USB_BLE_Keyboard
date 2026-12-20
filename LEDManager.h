#pragma once

#include <stdint.h>

#include "Config.h"

enum class LEDStatus {
  Connected,
  OpenPairing,
  SavedReconnect,
  UnexpectedReconnect
};

class LEDManager {
public:
  void begin();
  void setSlot(uint8_t slot);
  void setStatus(LEDStatus status);
  void setIdle(bool idle);
  void wake();
  void showClearFeedback(bool allSlots);
  void turnOff();
  void update(uint32_t nowMs);

private:
  void render(uint32_t nowMs);
  void writeLed(uint8_t index, bool lit, uint8_t brightness);

  uint8_t _slot = 0;
  LEDStatus _status = LEDStatus::Connected;
  bool _idle = false;
  bool _clearActive = false;
  bool _clearAllSlots = false;
  uint8_t _clearSlot = 0;
  uint32_t _clearStartedAtMs = 0;
  uint32_t _phaseStartedAtMs = 0;
  bool _pwmAvailable[DEVICE_SLOT_COUNT] = {false, false, false};
};
