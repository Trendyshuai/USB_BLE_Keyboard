#include "Config.h"
#include "ButtonManager.h"
#include "BLEManager.h"
#include "LEDManager.h"
#include "USBManager.h"
#include "BatteryManager.h"

ButtonManager buttonManager;
LEDManager ledManager;
USBManager usbManager;
BLEManager bleManager;
BatteryManager batteryManager;

// 初始化串口及各功能模块；USB 或 BLE 初始化失败时保留错误日志。
void setup() {
    Serial.begin(115200);
    delay(300);

    Serial.println();
    Serial.println("================================");
    Serial.println("ESP32-S3 USB to BLE Keyboard");
    Serial.println("Arduino-ESP32 Core 3.3.12");
    Serial.println("================================");

    buttonManager.begin();
    ledManager.begin();
    batteryManager.begin();
    batteryManager.update();

    const bool usbReady = usbManager.begin();
    if (!usbReady) {
        Serial.println("[ERROR] USB Host initialization failed");
    }

    const bool bleReady = bleManager.begin();
    if (!bleReady) {
        Serial.println("[ERROR] BLE HID initialization failed");
    }
    bleManager.setBatteryLevel(batteryManager.levelPercent());

    Serial.printf("[BATTERY] %u%% (%u mV)\n",
                  static_cast<unsigned>(batteryManager.levelPercent()),
                  static_cast<unsigned>(batteryManager.voltageMv()));

    if (usbReady) {
        Serial.println("[READY] Insert a USB keyboard");
    }
    if (bleReady) {
        Serial.println("[READY] Short press: next Bluetooth host slot");
        Serial.println("[READY] Long press: clear pairing for the selected slot");
    }
}

// 每轮先处理 USB 主机事件，再转发键盘报告并处理 BLE、按键和 LED 状态。
void loop() {
    static bool wasConnected = false;
    if (batteryManager.update()) {
        bleManager.setBatteryLevel(batteryManager.levelPercent());
        Serial.printf("[BATTERY] %u%% (%u mV)\n",
                      static_cast<unsigned>(batteryManager.levelPercent()),
                      static_cast<unsigned>(batteryManager.voltageMv()));
    }

    usbManager.task();

    KeyboardReport report;
    if (usbManager.readReport(report)) {
        bleManager.sendKeyboardReport(report);
    }

    bleManager.update();

    // 连接建立后补发当前键盘状态，覆盖 BLE 断开期间发生的按键变化。
    const bool connected = bleManager.isConnected();
    if (connected && !wasConnected) {
        usbManager.currentReport(report);
        bleManager.sendKeyboardReport(report);
    }
    wasConnected = connected;

    const ButtonEvent event = buttonManager.update();

    if (event == BUTTON_SHORT_PRESS) {
        const uint8_t nextSlot =
            (bleManager.activeSlot() + 1) % DEVICE_SLOT_COUNT;
        if (bleManager.setActiveSlot(nextSlot)) {
            Serial.printf("[BUTTON] Switching to slot %u\n",
                          static_cast<unsigned>(nextSlot + 1));
        } else {
            Serial.println("[BUTTON] Slot switch failed");
        }
    } else if (event == BUTTON_LONG_PRESS) {
        bleManager.clearActivePairing();
    }

    ledManager.update(bleManager.activeSlot(), bleManager.isConnected());
}
