#include "BLEReportManager.h"

#include <Arduino.h>
#include "Config.h"

BLEReportManager::BLEReportManager()
  : _inputReport(nullptr),
    _connected(false),
    _subscribed(false),
    _connHandle(BLE_HS_CONN_HANDLE_NONE),
    _stateVersion(0),
    _lastUsbActivityMs(0),
    _nextAttemptMs(0),
    _heartbeatAtMs(0),
    _releaseVersion(0),
    _lastNotifyErrorLogMs(0),
    _releaseStage(0),
    _dirty(false),
    _reinforceRelease(false),
    _retryReleaseExtra(false),
    _idle(false) {}

void BLEReportManager::begin(NimBLECharacteristic* inputReport) {
  _inputReport = inputReport;
  const uint32_t now = millis();
  _lastUsbActivityMs = now;
  _heartbeatAtMs = now + BLE_IDLE_HEARTBEAT_MS;
  _latest = KeyboardReport();
  _inputReport->setValue(reinterpret_cast<const uint8_t*>(&_latest), sizeof(_latest));
}

// 仅在连接有效、订阅已建立且加密完成后才允许发送 HID 通知。
void BLEReportManager::setLinkState(bool connected, bool subscribed, uint16_t connHandle) {
  const bool wasReady = ready();
  const uint16_t oldHandle = _connHandle;
  _connected = connected;
  _subscribed = subscribed;
  _connHandle = connected ? connHandle : BLE_HS_CONN_HANDLE_NONE;
  const bool isReady = ready();
  const uint32_t now = millis();

  if (!isReady) {
    if (wasReady || _dirty || _releaseStage != 0) {
      _dirty = false;
      _nextAttemptMs = 0;
      _releaseStage = 0;
      _reinforceRelease = false;
      _retryReleaseExtra = false;
    }
    return;
  }

  if (!wasReady || oldHandle != connHandle) {
    _dirty = true;
    _nextAttemptMs = now;
    _releaseStage = 0;
    _reinforceRelease = _latest.isReleased();
    _retryReleaseExtra = false;
    _heartbeatAtMs = now + BLE_IDLE_HEARTBEAT_MS;
  }
}

void BLEReportManager::submitReport(const KeyboardReport& report, bool forceRelease) {
  const bool changed = report != _latest;
  _latest = report;
  if (!changed && !forceRelease) {
    return;
  }

  const uint32_t now = millis();
  ++_stateVersion;
  if (changed && !forceRelease) {
    _lastUsbActivityMs = now;
    _idle = false;
    _heartbeatAtMs = now + BLE_IDLE_HEARTBEAT_MS;
  }

  _releaseStage = 0;
  _retryReleaseExtra = false;
  _reinforceRelease = ready() && report.isReleased();
  _dirty = ready();
  _nextAttemptMs = now;
}

// 实体按键也会重置键盘空闲计时，并退出空闲状态。
void BLEReportManager::notifyUserActivity(uint32_t nowMs) {
  const bool wasIdle = _idle;
  _idle = false;
  _lastUsbActivityMs = nowMs;
  _heartbeatAtMs = nowMs + BLE_IDLE_HEARTBEAT_MS;
  if (wasIdle) {
    Serial.println(F("[BLE] Idle mode left by physical button; idle timer restarted"));
  }
}

bool BLEReportManager::sendLatest() {
  if (!ready() || _inputReport == nullptr) {
    return false;
  }

  _inputReport->setValue(reinterpret_cast<const uint8_t*>(&_latest), sizeof(_latest));
  const bool sent = _inputReport->notify(_connHandle);
  if (!sent && millis() - _lastNotifyErrorLogMs >= 1000) {
    _lastNotifyErrorLogMs = millis();
    Serial.println(F("[BLE] HID notify failed; latest state retained for retry"));
  }
  return sent;
}

void BLEReportManager::advanceReleaseRepeat(uint32_t nowMs) {
  // 对释放报告分阶段重复发送，降低 BLE 通知丢失后主机残留按键状态的风险。
  if (_releaseStage == 1) {
    _releaseStage = 2;
    _nextAttemptMs = nowMs + BLE_RELEASE_REPEAT_2_MS;
  } else {
    _releaseStage = 0;
    _nextAttemptMs = 0;
  }
}

void BLEReportManager::update(uint32_t nowMs) {
  // 空闲只影响省电状态跟踪，不会关闭 USB 或 BLE；脏报告按时间重试发送。
  if (!_idle && nowMs - _lastUsbActivityMs >= BLE_IDLE_TIMEOUT_MS) {
    _idle = true;
    Serial.println(F("[BLE] Keyboard idle mode entered; BLE and USB remain active"));
  }

  if (!ready()) {
    return;
  }

  if (_releaseStage != 0 && (_releaseVersion != _stateVersion || !_latest.isReleased())) {
    _releaseStage = 0;
    _retryReleaseExtra = false;
  }

  if (_dirty && timeReached(nowMs, _nextAttemptMs)) {
    const bool retryingExtra = _retryReleaseExtra;
    if (sendLatest()) {
      _dirty = false;
      if (retryingExtra) {
        _retryReleaseExtra = false;
        advanceReleaseRepeat(nowMs);
      } else {
        if (_reinforceRelease && _latest.isReleased()) {
          _releaseVersion = _stateVersion;
          _releaseStage = 1;
          _nextAttemptMs = nowMs + BLE_RELEASE_REPEAT_1_MS;
        }
        _reinforceRelease = false;
        _heartbeatAtMs = nowMs + BLE_IDLE_HEARTBEAT_MS;
      }
    } else {
      _nextAttemptMs = nowMs + BLE_REPORT_RETRY_MS;
    }
    return;
  }

  if (!_dirty && _releaseStage != 0 && timeReached(nowMs, _nextAttemptMs)) {
    if (sendLatest()) {
      advanceReleaseRepeat(nowMs);
    } else {
      _dirty = true;
      _retryReleaseExtra = true;
      _nextAttemptMs = nowMs + BLE_REPORT_RETRY_MS;
    }
    return;
  }

  if (!_dirty && !_idle && _latest.isReleased() && timeReached(nowMs, _heartbeatAtMs)) {
    _heartbeatAtMs = nowMs + BLE_IDLE_HEARTBEAT_MS;
    if (!sendLatest()) {
      _reinforceRelease = false;
      _retryReleaseExtra = false;
      _dirty = true;
      _nextAttemptMs = nowMs + BLE_REPORT_RETRY_MS;
    }
  }
}
