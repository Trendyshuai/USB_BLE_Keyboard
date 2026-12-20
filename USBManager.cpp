#include "USBManager.h"

USBManager::USBManager() : _keyboard(*this) {}

void USBManager::begin() {
  if (!_registered) {
    _keyboard.registerWithHost();
    _keyboard.setNotifyOnChangeOnly(true);
    _keyboard.setLockHandling(true);
    _keyboard.setReportCallback(onKeyboardReport, this);
    _registered = true;
  }
  startHost(millis());
}

void USBManager::startHost(uint32_t nowMs) {
  if (_hostStarted) {
    return;
  }

  // USB Host 启动失败时不阻塞主循环，按配置间隔重试。
  if (USBHost.begin()) {
    _hostStarted = true;
    Serial.println(F("[USB] Host initialized"));
    return;
  }

  _nextRetryMs = nowMs + USB_HOST_RETRY_MS;
  log_e("[USBManager] USBHost.begin() failed; retrying in %lu ms", static_cast<unsigned long>(USB_HOST_RETRY_MS));
}

void USBManager::update(uint32_t nowMs) {
  if (!_hostStarted && static_cast<int32_t>(nowMs - _nextRetryMs) >= 0) {
    startHost(nowMs);
  }
  USBHost.task();
}

bool USBManager::readReport(KeyboardReport& report, bool& forcedRelease) {
  forcedRelease = false;

  // USB 回调与主循环共享环形队列，读取时在临界区内更新队列游标。
  portENTER_CRITICAL(&_queueMux);
  if (_count == 0) {
    portEXIT_CRITICAL(&_queueMux);
    return false;
  }

  const QueueEntry& entry = _queue[_tail];
  report = entry.report;
  forcedRelease = entry.forcedRelease;
  _tail = static_cast<uint8_t>((_tail + 1U) % USB_REPORT_QUEUE_SIZE);
  --_count;
  portEXIT_CRITICAL(&_queueMux);
  return true;
}

bool USBManager::isKeyboardMounted() const {
  portENTER_CRITICAL(&_queueMux);
  const bool mounted = _keyboardMounted;
  portEXIT_CRITICAL(&_queueMux);
  return mounted;
}

void USBManager::onKeyboardReport(uint8_t modifiers, const uint8_t keys[6], void* arg) {
  USBManager* manager = static_cast<USBManager*>(arg);
  if (manager == nullptr) {
    return;
  }
  manager->enqueueReport(KeyboardReport(modifiers, keys), false);
}

void USBManager::enqueueReport(const KeyboardReport& report, bool forcedRelease) {
  portENTER_CRITICAL(&_queueMux);
  if (!forcedRelease && !_keyboardMounted) {
    portEXIT_CRITICAL(&_queueMux);
    return;
  }
  // 队列满时丢弃最旧报告，优先保留最新键盘状态。
  if (_count == USB_REPORT_QUEUE_SIZE) {
    _tail = static_cast<uint8_t>((_tail + 1U) % USB_REPORT_QUEUE_SIZE);
    --_count;
  }

  _queue[_head].report = report;
  _queue[_head].forcedRelease = forcedRelease;
  _head = static_cast<uint8_t>((_head + 1U) % USB_REPORT_QUEUE_SIZE);
  ++_count;
  portEXIT_CRITICAL(&_queueMux);
}

void USBManager::onKeyboardMounted() {
  portENTER_CRITICAL(&_queueMux);
  _keyboardMounted = true;
  portEXIT_CRITICAL(&_queueMux);
}

void USBManager::onKeyboardUnmounted() {
  // 键盘拔出时丢弃旧输入并排入释放报告，防止 BLE 主机残留按键按下状态。
  portENTER_CRITICAL(&_queueMux);
  _keyboardMounted = false;
  _head = 0;
  _tail = 0;
  _count = 0;
  _queue[0].report = KeyboardReport();
  _queue[0].forcedRelease = true;
  _head = static_cast<uint8_t>(1U % USB_REPORT_QUEUE_SIZE);
  _count = 1;
  portEXIT_CRITICAL(&_queueMux);
}

bool USBManager::KeyboardDriver::claim(
  uint8_t dev_addr,
  uint8_t idx,
  uint8_t protocol,
  const uint8_t* report_desc,
  uint16_t desc_len
) {
  const bool claimed = USBHostHIDKeyboard::claim(dev_addr, idx, protocol, report_desc, desc_len);
  if (claimed) {
    _manager.onKeyboardMounted();
  }
  return claimed;
}

void USBManager::KeyboardDriver::onUnmount(uint8_t dev_addr, uint8_t idx) {
  if (!matches(dev_addr, idx)) {
    return;
  }
  USBHostHIDKeyboard::onUnmount(dev_addr, idx);
  _manager.onKeyboardUnmounted();
}
