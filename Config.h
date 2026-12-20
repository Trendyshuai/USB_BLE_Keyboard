#pragma once

#include <stdint.h>

static constexpr char DEVICE_ID[] = "ESP32-S3-USB-BLE-Keyboard";
static constexpr char FIRMWARE_VERSION[] = "1.0.0";
static constexpr uint32_t SERIAL_BAUD_RATE = 115200;

static constexpr uint8_t DEVICE_SLOT_COUNT = 3;
static constexpr const char* DEVICE_SLOT_NAMES[DEVICE_SLOT_COUNT] = {
  "ESP32-BLE-1",
  "ESP32-BLE-2",
  "ESP32-BLE-3"
};
static constexpr char BLE_PREFERENCES_NAMESPACE[] = "blekbd";

static constexpr uint8_t LED1_PIN = 21;
static constexpr uint8_t LED2_PIN = 47;
static constexpr uint8_t LED3_PIN = 48;
static constexpr uint8_t LED_PINS[DEVICE_SLOT_COUNT] = {LED1_PIN, LED2_PIN, LED3_PIN};
static constexpr bool LED_ACTIVE_LOW = true;
static constexpr uint32_t LED_PWM_FREQUENCY_HZ = 5000;
static constexpr uint8_t LED_PWM_RESOLUTION_BITS = 8;
static constexpr uint8_t LED_NORMAL_BRIGHTNESS = 255;
static constexpr uint8_t LED_IDLE_BRIGHTNESS = 12;
static constexpr uint32_t LED_SLOW_BLINK_INTERVAL_MS = 700;
static constexpr uint32_t LED_MEDIUM_BLINK_INTERVAL_MS = 260;
static constexpr uint32_t LED_FAST_BLINK_INTERVAL_MS = 120;
static constexpr uint32_t LED_CLEAR_BLINK_INTERVAL_MS = 60;
static constexpr uint32_t LED_CLEAR_FEEDBACK_MS = 800;

static constexpr uint8_t BUTTON_PIN = 4;
static constexpr uint32_t BUTTON_DEBOUNCE_MS = 30;
static constexpr uint32_t BUTTON_LONG_PRESS_MS = 2000;
static constexpr uint32_t BUTTON_RESET_HOLD_MS = 5000;

static constexpr uint8_t USB_REPORT_QUEUE_SIZE = 16;
static constexpr uint32_t USB_HOST_RETRY_MS = 5000;

static constexpr uint8_t BLE_KEYBOARD_REPORT_ID = 1;
static constexpr uint16_t BLE_ADVERTISING_MIN_INTERVAL = 32;  // 20 ms，单位为 0.625 ms。
static constexpr uint16_t BLE_ADVERTISING_MAX_INTERVAL = 48;  // 30 ms，单位为 0.625 ms。
static constexpr uint32_t BLE_ADVERTISING_CHECK_MS = 100;
static constexpr uint32_t BLE_SECURITY_DELAY_MS = 300;
static constexpr uint32_t BLE_SECURITY_RETRY_MS = 1000;
static constexpr uint32_t BLE_SECURITY_TIMEOUT_MS = 15000;
static constexpr uint16_t BLE_CONN_PREF_MIN_INTERVAL = 6;   // 7.5 ms，单位为 1.25 ms。
static constexpr uint16_t BLE_CONN_PREF_MAX_INTERVAL = 9;   // 11.25 ms。
static constexpr uint16_t BLE_CONN_FALLBACK_MIN_INTERVAL = 9;   // 11.25 ms。
static constexpr uint16_t BLE_CONN_FALLBACK_MAX_INTERVAL = 12;  // 15 ms。
static constexpr uint16_t BLE_CONN_LATENCY = 0;
static constexpr uint16_t BLE_CONN_SUPERVISION_TIMEOUT = 400;  // 4 秒，单位为 10 ms。
static constexpr uint32_t BLE_CONN_PARAMS_RETRY_MS = 2000;
static constexpr uint32_t BLE_OPERATION_RETRY_MS = 500;

static constexpr uint32_t BLE_REPORT_RETRY_MS = 5;
static constexpr uint32_t BLE_RELEASE_REPEAT_1_MS = 50;
static constexpr uint32_t BLE_RELEASE_REPEAT_2_MS = 100;
static constexpr uint32_t BLE_IDLE_HEARTBEAT_MS = 1000;
static constexpr uint32_t BLE_IDLE_TIMEOUT_MS = 5UL * 60UL * 1000UL;
static constexpr uint32_t DEEP_SLEEP_AFTER_IDLE_MS = 15UL * 60UL * 1000UL;  // 进入空闲模式后继续空闲 15 分钟再休眠。
static constexpr int16_t DEEP_SLEEP_WAKE_PIN = -BUTTON_PIN;  // 0=仅 RST/EN；负数=对应 GPIO 低电平唤醒；正数=高电平唤醒。

static constexpr uint8_t BATTERY_ADC_PIN = 1;
static constexpr uint32_t BATTERY_R_HIGH_OHMS = 100000;
static constexpr uint32_t BATTERY_R_LOW_OHMS = 100000;
static constexpr float BATTERY_VOLTAGE_SCALE = 1.0f;
static constexpr int32_t BATTERY_VOLTAGE_OFFSET_MV = 0;
static constexpr uint16_t BATTERY_EMPTY_MV = 3000;
static constexpr uint16_t BATTERY_FULL_MV = 4200;
static constexpr uint32_t BATTERY_SAMPLE_INTERVAL_MS = 30000;
static constexpr uint8_t BATTERY_SAMPLE_COUNT = 4;
static constexpr uint32_t BATTERY_SAMPLE_GAP_US = 200;

static_assert(DEVICE_SLOT_COUNT == 3, "This firmware requires exactly three BLE slots.");
static_assert(USB_REPORT_QUEUE_SIZE > 1, "USB report queue must hold multiple reports.");
static_assert(BUTTON_LONG_PRESS_MS < BUTTON_RESET_HOLD_MS, "Full reset must have priority over long press.");
static_assert(BATTERY_SAMPLE_COUNT > 0, "At least one ADC sample is required.");
static_assert(BATTERY_FULL_MV > BATTERY_EMPTY_MV, "Battery calibration endpoints are invalid.");
