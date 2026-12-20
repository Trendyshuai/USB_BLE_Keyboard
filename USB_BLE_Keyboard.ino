#include <Arduino.h>
#include <esp_arduino_version.h>

#include "BLEManager.h"
#include "BatteryManager.h"
#include "ButtonManager.h"
#include "Config.h"
#include "KeyboardReport.h"
#include "LEDManager.h"
#include "USBManager.h"

USBManager usbManager;
LEDManager ledManager;
ButtonManager buttonManager;
BatteryManager batteryManager;
BLEManager bleManager;

bool lastKeyboardMounted = false;
bool lastIdleState = false;

// 初始化 USB Host、按键、指示灯、电池采样和 BLE HID 服务。
void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  delay(200);
  Serial.printf("\n[%s] firmware %s\n", DEVICE_ID, FIRMWARE_VERSION);
  Serial.printf("[BOOT] Arduino-ESP32 %s\n", ESP_ARDUINO_VERSION_STR);

  buttonManager.begin();
  ledManager.begin();
  batteryManager.begin();
  usbManager.begin();

  if (!bleManager.begin()) {
    Serial.println(F("[BOOT] BLE initialization failed; inspect the error log and restart after correcting the cause"));
  }

  ledManager.setSlot(bleManager.currentSlot());
  ledManager.setStatus(bleManager.ledStatus());
  lastIdleState = bleManager.isIdle();
  lastKeyboardMounted = usbManager.isKeyboardMounted();
}

// 主循环先及时转发 USB 键盘报告，再处理按键、BLE 状态维护和低频电池采样。
void loop() {
  const uint32_t now = millis();

  // 始终先处理 USB 事件和报告，再执行较慢的周期性任务。
  usbManager.update(now);
  const bool keyboardMounted = usbManager.isKeyboardMounted();
  if (keyboardMounted != lastKeyboardMounted) {
    Serial.printf("[USB] Keyboard %s\n", keyboardMounted ? "mounted" : "unmounted; all keys released");
    lastKeyboardMounted = keyboardMounted;
  }

  KeyboardReport report;
  bool forcedRelease = false;
  while (usbManager.readReport(report, forcedRelease)) {
    bleManager.submitKeyboardReport(report, forcedRelease);
  }

  const ButtonEvent buttonEvent = buttonManager.update(bleManager.currentSlot(), now);
  if (buttonManager.consumeActivity()) {
    ledManager.wake();
    // 实体按键操作退出空闲亮度模式，并从此刻重新计算空闲时间。
    bleManager.notifyUserActivity(now);
  }

  // 短按切槽；长按清除按下时所在槽位的配对；超长按清除全部配对。
  switch (buttonEvent.type) {
    case ButtonEventType::ShortPress:
      bleManager.switchSlot((buttonEvent.slot + 1) % DEVICE_SLOT_COUNT);
      break;
    case ButtonEventType::SlotClearFeedback:
      ledManager.showClearFeedback(false);
      break;
    case ButtonEventType::LongPress:
      if (bleManager.requestClearSlot(buttonEvent.slot)) {
        ledManager.showClearFeedback(false);
      }
      break;
    case ButtonEventType::ResetAll:
      if (bleManager.requestClearAll()) {
        ledManager.showClearFeedback(true);
      }
      break;
    case ButtonEventType::None:
      break;
  }

  bleManager.update(now);

  // BLE 管理器通过状态接口驱动当前槽位 LED；清除操作完成后再显示反馈。
  bool clearAllSlots = false;
  if (bleManager.consumeClearFeedback(clearAllSlots)) {
    ledManager.showClearFeedback(clearAllSlots);
  }
  ledManager.setSlot(bleManager.currentSlot());
  ledManager.setStatus(bleManager.ledStatus());

  const bool idle = bleManager.isIdle();
  if (idle != lastIdleState) {
    lastIdleState = idle;
    ledManager.setIdle(idle);
  }
  ledManager.update(millis());

  // 电量仅在采样结果首次产生或百分比变化时更新 BLE 电池服务。
  if (batteryManager.update(now)) {
    const uint8_t percentage = batteryManager.getPercentage();
    bleManager.setBatteryLevel(percentage);
    Serial.printf("[BAT] %u%%, %lu mV\n",
                  percentage,
                  static_cast<unsigned long>(batteryManager.getVoltageMillivolts()));
  }

  delay(1);
}
