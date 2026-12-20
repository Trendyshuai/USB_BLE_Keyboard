#include "LEDManager.h"

#include <Arduino.h>

void LEDManager::begin() {
  for (uint8_t i = 0; i < DEVICE_SLOT_COUNT; ++i) {
    pinMode(LED_PINS[i], OUTPUT);
    digitalWrite(LED_PINS[i], LED_ACTIVE_LOW ? HIGH : LOW);
    _pwmAvailable[i] = ledcAttach(LED_PINS[i], LED_PWM_FREQUENCY_HZ, LED_PWM_RESOLUTION_BITS);
  }
  _phaseStartedAtMs = millis();
  render(_phaseStartedAtMs);
}

void LEDManager::setSlot(uint8_t slot) {
  if (slot >= DEVICE_SLOT_COUNT || slot == _slot) {
    return;
  }
  _slot = slot;
  wake();
}

void LEDManager::setStatus(LEDStatus status) {
  if (_status == status) {
    return;
  }
  _status = status;
  _phaseStartedAtMs = millis();
  render(_phaseStartedAtMs);
}

void LEDManager::setIdle(bool idle) {
  _idle = idle;
  render(millis());
}

void LEDManager::wake() {
  _idle = false;
  _phaseStartedAtMs = millis();
  render(_phaseStartedAtMs);
}

void LEDManager::showClearFeedback(bool allSlots) {
  _clearActive = true;
  _clearAllSlots = allSlots;
  _clearSlot = _slot;
  _clearStartedAtMs = millis();
  render(_clearStartedAtMs);
}

void LEDManager::update(uint32_t nowMs) {
  render(nowMs);
}

void LEDManager::render(uint32_t nowMs) {
  if (_clearActive && static_cast<uint32_t>(nowMs - _clearStartedAtMs) >= LED_CLEAR_FEEDBACK_MS) {
    _clearActive = false;
  }

  uint32_t intervalMs = 0;
  uint32_t phaseStartedAtMs = _phaseStartedAtMs;
  if (_clearActive) {
    intervalMs = LED_CLEAR_BLINK_INTERVAL_MS;
    phaseStartedAtMs = _clearStartedAtMs;
  } else {
    switch (_status) {
      case LEDStatus::Connected:
        break;
      case LEDStatus::OpenPairing:
        intervalMs = LED_SLOW_BLINK_INTERVAL_MS;
        break;
      case LEDStatus::SavedReconnect:
        intervalMs = LED_MEDIUM_BLINK_INTERVAL_MS;
        break;
      case LEDStatus::UnexpectedReconnect:
        intervalMs = LED_FAST_BLINK_INTERVAL_MS;
        break;
    }
  }

  const bool lit = intervalMs == 0 || ((nowMs - phaseStartedAtMs) / intervalMs) % 2U == 0;
  const uint8_t brightness = _idle && !_clearActive ? LED_IDLE_BRIGHTNESS : LED_NORMAL_BRIGHTNESS;
  for (uint8_t i = 0; i < DEVICE_SLOT_COUNT; ++i) {
    const bool selected = _clearActive ? (_clearAllSlots || i == _clearSlot) : i == _slot;
    writeLed(i, selected && lit, brightness);
  }
}

void LEDManager::writeLed(uint8_t index, bool lit, uint8_t brightness) {
  const uint8_t pin = LED_PINS[index];
  if (_pwmAvailable[index]) {
    const uint32_t maxDuty = (1UL << LED_PWM_RESOLUTION_BITS) - 1UL;
    uint32_t duty = (static_cast<uint32_t>(brightness) * maxDuty + 127UL) / 255UL;
    if (LED_ACTIVE_LOW) {
      duty = maxDuty - duty;
    }
    if (ledcWrite(pin, lit ? duty : (LED_ACTIVE_LOW ? maxDuty : 0UL))) {
      return;
    }

    ledcDetach(pin);
    _pwmAvailable[index] = false;
    pinMode(pin, OUTPUT);
  }

  digitalWrite(pin, lit && brightness != 0 ? (LED_ACTIVE_LOW ? LOW : HIGH) : (LED_ACTIVE_LOW ? HIGH : LOW));
}
