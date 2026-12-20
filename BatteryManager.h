#pragma once

#include <stdint.h>

class BatteryManager {
public:
  void begin();
  bool update(uint32_t nowMs);
  uint8_t getPercentage() const;
  uint32_t getVoltageMillivolts() const;

private:
  uint8_t _percentage = 0;
  uint32_t _voltageMillivolts = 0;
  uint32_t _lastSampleMs = 0;
  bool _hasSample = false;
};
