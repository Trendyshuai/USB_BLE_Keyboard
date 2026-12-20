#include <Arduino.h>
#include <esp_arduino_version.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>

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
bool idleSleepTimerActive = false;
uint32_t idleStartedAtMs = 0;

void restoreWakePin(gpio_num_t wakePin, uint8_t pinNumber, bool wakeOnHigh) {
  const esp_err_t deinitError = rtc_gpio_deinit(wakePin);
  if (deinitError != ESP_OK) {
    Serial.printf("[PWR] Failed to restore GPIO%u from RTC mode: %d\n",
                  pinNumber,
                  static_cast<int>(deinitError));
  }

  const uint8_t pullMode = pinNumber == BUTTON_PIN ? INPUT_PULLUP : (wakeOnHigh ? INPUT_PULLDOWN : INPUT_PULLUP);
  pinMode(pinNumber, pullMode);
  const esp_err_t powerError = esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_AUTO);
  if (powerError != ESP_OK) {
    Serial.printf("[PWR] Failed to restore RTC peripheral power policy: %d\n", static_cast<int>(powerError));
  }
}

void restoreButtonInput(uint8_t pinNumber) {
  if (pinNumber == BUTTON_PIN) {
    pinMode(BUTTON_PIN, INPUT_PULLUP);
  }
}

// 按配置选择 RTC GPIO 的高/低电平唤醒；0 表示不配置 GPIO 唤醒源。
bool configureDeepSleepWakeup() {
  const esp_err_t disableError = esp_sleep_disable_ext1_wakeup_io(0);
  if (disableError != ESP_OK) {
    Serial.printf("[PWR] Failed to clear previous GPIO wake sources: %d\n", static_cast<int>(disableError));
    return false;
  }
  if (DEEP_SLEEP_WAKE_PIN == 0) {
    return true;
  }

  const int32_t configuredPin = DEEP_SLEEP_WAKE_PIN;
  const bool wakeOnHigh = configuredPin > 0;
  const int32_t pinNumber = wakeOnHigh ? configuredPin : -configuredPin;
  if (pinNumber <= 0 || pinNumber >= GPIO_NUM_MAX) {
    Serial.printf("[PWR] Invalid deep-sleep wake GPIO setting: %d\n", DEEP_SLEEP_WAKE_PIN);
    return false;
  }

  const gpio_num_t wakePin = static_cast<gpio_num_t>(pinNumber);
  if (!esp_sleep_is_valid_wakeup_gpio(wakePin)) {
    Serial.printf("[PWR] GPIO%ld is not a valid deep-sleep wake pin\n", static_cast<long>(pinNumber));
    return false;
  }
  for (uint8_t ledPin : LED_PINS) {
    if (pinNumber == ledPin) {
      Serial.printf("[PWR] GPIO%ld is assigned to an LED and cannot be used as a wake pin\n",
                    static_cast<long>(pinNumber));
      return false;
    }
  }
  if (pinNumber == BATTERY_ADC_PIN) {
    Serial.printf("[PWR] GPIO%ld is assigned to battery sensing and cannot be used as a wake pin\n",
                  static_cast<long>(pinNumber));
    return false;
  }
  // 按触发电平配置内部上/下拉；若未进入睡眠则恢复实体按键的低电平输入模式。
  pinMode(static_cast<uint8_t>(pinNumber), wakeOnHigh ? INPUT_PULLDOWN : INPUT_PULLUP);
  const int activeLevel = wakeOnHigh ? HIGH : LOW;
  if (digitalRead(static_cast<uint8_t>(pinNumber)) == activeLevel) {
    Serial.printf("[PWR] GPIO%ld is already at its wake level; deep sleep canceled\n", static_cast<long>(pinNumber));
    restoreButtonInput(static_cast<uint8_t>(pinNumber));
    return false;
  }

  esp_err_t error = esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
  if (error != ESP_OK) {
    Serial.printf("[PWR] Failed to keep RTC peripherals enabled: %d\n", static_cast<int>(error));
    restoreButtonInput(static_cast<uint8_t>(pinNumber));
    return false;
  }

  error = rtc_gpio_init(wakePin);
  if (error == ESP_OK) {
    error = rtc_gpio_set_direction(wakePin, RTC_GPIO_MODE_INPUT_ONLY);
  }
  if (error == ESP_OK) {
    error = wakeOnHigh ? rtc_gpio_pulldown_en(wakePin) : rtc_gpio_pullup_en(wakePin);
  }
  if (error == ESP_OK) {
    error = wakeOnHigh ? rtc_gpio_pullup_dis(wakePin) : rtc_gpio_pulldown_dis(wakePin);
  }
  if (error != ESP_OK) {
    Serial.printf("[PWR] Failed to configure GPIO%ld as RTC wake input: %d\n",
                  static_cast<long>(pinNumber),
                  static_cast<int>(error));
    restoreWakePin(wakePin, static_cast<uint8_t>(pinNumber), wakeOnHigh);
    return false;
  }

  const esp_sleep_ext1_wakeup_mode_t wakeMode = wakeOnHigh ? ESP_EXT1_WAKEUP_ANY_HIGH : ESP_EXT1_WAKEUP_ANY_LOW;
  error = esp_sleep_enable_ext1_wakeup_io(1ULL << pinNumber, wakeMode);
  if (error != ESP_OK) {
    Serial.printf("[PWR] Failed to enable GPIO%ld deep-sleep wakeup: %d\n",
                  static_cast<long>(pinNumber),
                  static_cast<int>(error));
    restoreWakePin(wakePin, static_cast<uint8_t>(pinNumber), wakeOnHigh);
    return false;
  }
  return true;
}

// 关闭 LED 并停止 BLE 广播后进入深度睡眠；板载 RST/EN 始终可硬件复位重启。
void enterDeepSleep() {
  ledManager.turnOff();
  NimBLEAdvertising* advertising = NimBLEDevice::getAdvertising();
  if (advertising != nullptr && !advertising->stop()) {
    Serial.println(F("[PWR] BLE advertising stop failed; proceeding to deep sleep"));
  }
  if (DEEP_SLEEP_WAKE_PIN == 0) {
    Serial.println(F("[PWR] Entering deep sleep; press board RST/EN to restart"));
  } else {
    const int32_t pinNumber = DEEP_SLEEP_WAKE_PIN > 0
                                ? DEEP_SLEEP_WAKE_PIN
                                : -static_cast<int32_t>(DEEP_SLEEP_WAKE_PIN);
    Serial.printf("[PWR] Entering deep sleep; GPIO%ld %s or board RST/EN to restart\n",
                  static_cast<long>(pinNumber),
                  DEEP_SLEEP_WAKE_PIN > 0 ? "high level" : "low level");
  }
  Serial.flush();
  esp_deep_sleep_start();
}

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

  if (!idle) {
    idleSleepTimerActive = false;
  } else if (!idleSleepTimerActive) {
    idleSleepTimerActive = true;
    idleStartedAtMs = now;
  } else if (static_cast<uint32_t>(now - idleStartedAtMs) >= DEEP_SLEEP_AFTER_IDLE_MS &&
             bleManager.isKeyboardReportReleased()) {
    // 空闲模式持续到配置时长且没有按住的键时才休眠，避免 BLE 主机残留按键状态。
    if (configureDeepSleepWakeup()) {
      enterDeepSleep();
    }
    // 配置失败或按键正被按下时，重新计时后再试，避免每轮循环重复报错。
    idleSleepTimerActive = false;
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
