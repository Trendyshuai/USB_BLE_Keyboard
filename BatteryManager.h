#pragma once

#include <Arduino.h>
#include "Config.h"

class BatteryManager {
public:
    void begin();
    // 返回 true 表示首次采样或电量百分比发生变化。
    bool update();
    uint8_t levelPercent() const;
    uint16_t voltageMv() const;

private:
    uint32_t _lastSampleMs = 0;
    uint16_t _voltageMv = 0;
    uint8_t _levelPercent = 0;
    bool _hasSample = false;
};