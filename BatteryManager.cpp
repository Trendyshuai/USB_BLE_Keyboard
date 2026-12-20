#include "BatteryManager.h"

#include <Arduino.h>

#include "Config.h"

void BatteryManager::begin() {
  // 配置 ADC 分辨率与衰减，提升电池分压输入的可测范围。
  analogReadResolution(12);
  analogSetPinAttenuation(BATTERY_ADC_PIN, ADC_11db);
}

bool BatteryManager::update(uint32_t nowMs) {
  if (_hasSample && static_cast<uint32_t>(nowMs - _lastSampleMs) < BATTERY_SAMPLE_INTERVAL_MS) {
    return false;
  }
  _lastSampleMs = nowMs;

  // 多次读取取平均，再按分压比和校准参数还原电池电压。
  uint32_t sampleSum = 0;
  for (uint8_t i = 0; i < BATTERY_SAMPLE_COUNT; ++i) {
    if (i != 0) {
      delayMicroseconds(BATTERY_SAMPLE_GAP_US);
    }
    sampleSum += analogReadMilliVolts(BATTERY_ADC_PIN);
  }

  const float adcMillivolts = static_cast<float>(sampleSum) / BATTERY_SAMPLE_COUNT;
  const float dividerScale = static_cast<float>(BATTERY_R_HIGH_OHMS + BATTERY_R_LOW_OHMS) / BATTERY_R_LOW_OHMS;
  float calibratedMillivolts = adcMillivolts * dividerScale * BATTERY_VOLTAGE_SCALE + BATTERY_VOLTAGE_OFFSET_MV;
  if (calibratedMillivolts < 0.0f) {
    calibratedMillivolts = 0.0f;
  }
  _voltageMillivolts = static_cast<uint32_t>(calibratedMillivolts + 0.5f);

  // 将空电压到满电压线性映射到 0-100%，并限制两端范围。
  uint8_t percentage = 0;
  if (_voltageMillivolts >= BATTERY_FULL_MV) {
    percentage = 100;
  } else if (_voltageMillivolts > BATTERY_EMPTY_MV) {
    percentage = static_cast<uint8_t>(
      ((_voltageMillivolts - BATTERY_EMPTY_MV) * 100UL) / (BATTERY_FULL_MV - BATTERY_EMPTY_MV)
    );
  }

  const bool changed = !_hasSample || percentage != _percentage;
  _percentage = percentage;
  _hasSample = true;
  return changed;
}

uint8_t BatteryManager::getPercentage() const {
  return _percentage;
}

uint32_t BatteryManager::getVoltageMillivolts() const {
  return _voltageMillivolts;
}
