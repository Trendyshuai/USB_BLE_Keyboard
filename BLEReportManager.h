#pragma once

#include <NimBLEDevice.h>
#include <stdint.h>
#include "KeyboardReport.h"

class BLEReportManager {
public:
  BLEReportManager();

  void begin(NimBLECharacteristic* inputReport);
  void setLinkState(bool connected, bool subscribed, uint16_t connHandle);
  void submitReport(const KeyboardReport& report, bool forceRelease = false);
  void notifyUserActivity(uint32_t nowMs);
  void update(uint32_t nowMs);

  bool isIdle() const { return _idle; }
  bool isCurrentReportReleased() const { return _latest.isReleased(); }

private:
  bool sendLatest();
  void advanceReleaseRepeat(uint32_t nowMs);
  bool ready() const { return _connected && _subscribed && _connHandle != BLE_HS_CONN_HANDLE_NONE; }
  static bool timeReached(uint32_t nowMs, uint32_t deadlineMs) {
    return static_cast<int32_t>(nowMs - deadlineMs) >= 0;
  }

  NimBLECharacteristic* _inputReport;
  bool _connected;
  bool _subscribed;
  uint16_t _connHandle;

  KeyboardReport _latest;
  uint32_t _stateVersion;
  uint32_t _lastUsbActivityMs;
  uint32_t _nextAttemptMs;
  uint32_t _heartbeatAtMs;
  uint32_t _releaseVersion;
  uint32_t _lastNotifyErrorLogMs;
  uint8_t _releaseStage;
  bool _dirty;
  bool _reinforceRelease;
  bool _retryReleaseExtra;
  bool _idle;
};
