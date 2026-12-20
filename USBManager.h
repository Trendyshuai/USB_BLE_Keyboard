#pragma once

#include <Arduino.h>
#include <USBHost.h>
#include <USBHostHIDKeyboard.h>

#include "Config.h"
#include "KeyboardReport.h"

class USBManager {
public:
  USBManager();

  void begin();
  void update(uint32_t nowMs);
  bool readReport(KeyboardReport& report, bool& forcedRelease);
  bool isKeyboardMounted() const;
  bool isHostStarted() const;

private:
  class KeyboardDriver : public USBHostHIDKeyboard {
  public:
    explicit KeyboardDriver(USBManager& manager) : _manager(manager) {}

    bool claim(uint8_t dev_addr, uint8_t idx, uint8_t protocol, const uint8_t* report_desc, uint16_t desc_len) override;
    void onUnmount(uint8_t dev_addr, uint8_t idx) override;

  private:
    USBManager& _manager;
  };

  struct QueueEntry {
    KeyboardReport report;
    bool forcedRelease = false;
  };

  static void onKeyboardReport(uint8_t modifiers, const uint8_t keys[6], void* arg);
  void startHost(uint32_t nowMs);
  void onKeyboardMounted();
  void onKeyboardUnmounted();
  void enqueueReport(const KeyboardReport& report, bool forcedRelease);

  KeyboardDriver _keyboard;
  QueueEntry _queue[USB_REPORT_QUEUE_SIZE];
  uint8_t _head = 0;
  uint8_t _tail = 0;
  uint8_t _count = 0;
  volatile bool _keyboardMounted = false;
  bool _registered = false;
  bool _hostStarted = false;
  uint32_t _nextRetryMs = 0;
  mutable portMUX_TYPE _queueMux = portMUX_INITIALIZER_UNLOCKED;
};
