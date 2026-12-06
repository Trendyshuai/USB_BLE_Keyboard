#include "BatteryManager.h"

static_assert(BATTERY_DIVIDER_LOW_OHMS > 0,
              "Battery divider lower resistor must be nonzero");
static_assert(BATTERY_FULL_MV > BATTERY_EMPTY_MV,
              "Full battery voltage must exceed empty voltage");

void BatteryManager::begin() {
    pinMode(BATTERY_ADC_PIN, INPUT);
    analogSetPinAttenuation(BATTERY_ADC_PIN, ADC_11db);
}

bool BatteryManager::update() {
    const uint32_t now = millis();
    if (_hasSample &&
        (uint32_t)(now - _lastSampleMs) < BATTERY_SAMPLE_INTERVAL_MS) {
        return false;
    }
    _lastSampleMs = now;

    uint32_t adcVoltageSum = 0;
    for (uint8_t sample = 0; sample < BATTERY_SAMPLE_COUNT; ++sample) {
        adcVoltageSum += analogReadMilliVolts(BATTERY_ADC_PIN);
        delayMicroseconds(500);
    }

    const uint32_t adcVoltageMv = adcVoltageSum / BATTERY_SAMPLE_COUNT;
    const uint32_t batteryVoltageMv =
        adcVoltageMv *
        (BATTERY_DIVIDER_HIGH_OHMS + BATTERY_DIVIDER_LOW_OHMS) /
        BATTERY_DIVIDER_LOW_OHMS;
    _voltageMv = static_cast<uint16_t>(batteryVoltageMv);

    uint8_t newLevel = 0;
    if (_voltageMv >= BATTERY_FULL_MV) {
        newLevel = 100;
    } else if (_voltageMv > BATTERY_EMPTY_MV) {
        newLevel = static_cast<uint8_t>(
            (static_cast<uint32_t>(_voltageMv - BATTERY_EMPTY_MV) * 100) /
            (BATTERY_FULL_MV - BATTERY_EMPTY_MV)
        );
    }

    const bool changed = !_hasSample || newLevel != _levelPercent;
    _levelPercent = newLevel;
    _hasSample = true;
    return changed;
}

uint8_t BatteryManager::levelPercent() const {
    return _levelPercent;
}

uint16_t BatteryManager::voltageMv() const {
    return _voltageMv;
}