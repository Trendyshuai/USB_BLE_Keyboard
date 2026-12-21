# USB to BLE Keyboard

## 中文

本项目运行于 ESP32-S3：通过 USB Host 连接 USB HID 键盘，并将键盘输入转发为 BLE HID 键盘报告。固件提供三个可独立配对的 BLE 槽位、状态指示灯、按键控制和电池电量上报。

### 功能

- USB 键盘报告转换为 BLE HID 键盘报告。
- 三个独立 BLE 槽位，广播名称分别为 `ESP32-BLE-1`、`ESP32-BLE-2` 和 `ESP32-BLE-3`。
- 每个槽位保存关联的配对主机地址，NimBLE 保存该主机的 BLE bond；已配对槽位使用面向该主机的定向可连接广播。其他设备不能通过该定向广播连接。
- 未配对槽位使用开放的可连接广播，等待新主机配对。
- 安全认证失败或超时会断开连接并保留现有配对数据，随后继续定向重连；若配对密钥已失效，需在设备和主机两侧清除配对后重新配对。
- BLE HID 报告在连接、加密且主机已订阅输入报告后发送。
- 电池电量通过 BLE HID Battery Service 上报。
- USB 键盘拔出时清空待发送输入，并安排一个按键释放报告，避免主机残留按键按下状态。
- 保持原有 5 分钟空闲模式；进入空闲模式后再持续空闲 15 分钟，之后按 `DEEP_SLEEP_WAKE_PIN` 配置进入深度睡眠。

> BLE 定向广播的可见性取决于扫描设备的行为；本项目保证的是广播指定目标地址，且连接回调仍会校验主机地址，而不是保证其他扫描器完全收不到无线数据包。

### 按键操作

按钮连接到 `BUTTON_PIN`（默认 GPIO 4，内部上拉，按下接地）。

| 操作 | 行为 |
| --- | --- |
| 短按（少于 2 秒） | 切换到下一个 BLE 槽位。 |
| 长按（至少 2 秒且不超过 5 秒） | 松开后清除当前按下时所在槽位的配对信息；长按期间 LED 显示清除提示。 |
| 持续按住超过 5 秒 | 按住达到阈值时请求清除所有槽位配对信息，不必等松开。 |

按键使用消抖处理。按下时会锁定当时的槽位，因此长按期间切换状态不会改变清除目标。

### LED 指示

通常只有当前选中槽位对应的 LED 显示连接状态；执行全部清除时三颗 LED 同时显示提示。LED 默认引脚为 GPIO 21、47、48，均为低电平点亮。

| 状态 | 表现 |
| --- | --- |
| 已连接 | 常亮。BLE 连接建立后即显示连接状态；键盘报告仍须等待加密和 HID 订阅完成。 |
| 未配对、开放配对 | 慢闪；每 700 ms 切换亮灭。 |
| 已配对、等待重连 | 中速闪烁；每 260 ms 切换亮灭。 |
| 已配对连接意外断开 | 快闪并尝试恢复广播；每 120 ms 切换亮灭。 |
| 清除配对提示 | 每 60 ms 切换亮灭，持续 800 ms；清除单个槽位时闪烁对应 LED，清除全部时三颗 LED 同时闪烁。 |

空闲 5 分钟后 LED 降低亮度；USB 键盘输入或实体按键操作会退出空闲亮度模式。

进入空闲模式后继续无键盘活动 15 分钟，ESP32-S3 会进入深度睡眠，LED 熄灭并保持熄灭、BLE 连接断开。唤醒 GPIO 由 `DEEP_SLEEP_WAKE_PIN` 配置；板载 RST/EN 始终可硬件复位重启。唤醒后 USB 键盘和 BLE 服务会重新初始化，保存的配对信息保留。深度睡眠时 USB 键盘本身不能唤醒设备。

### 槽位、地址与配对数据

- 当前选中槽位保存在 ESP32 NVS 的 `blekbd` 命名空间中。
- 每个槽位的配对主机地址元数据也保存在 NVS；NimBLE 保存的 bond 密钥用于安全连接。
- ESP32 芯片的 eFuse 基础 MAC 用于生成每个槽位稳定且互不相同的静态随机 BLE 地址。因此，正常刷写固件不会改变同一芯片、同一槽位的蓝牙地址。
- 开启 **Erase All Flash Before Sketch Upload** 会擦除 NVS 和 bond 数据。设备会忘记配对，需要重新配对；这不会擦除 eFuse MAC。

### 构建与刷写

1. 使用支持 ESP32-S3 USB Host 的 Arduino-ESP32 开发环境和对应硬件连接。
2. 安装与项目 API 兼容的 NimBLE-Arduino，以及提供 `USBHostHIDKeyboard.h` 的 USB Host HID Keyboard 库。
3. 打开 `USB_BLE_Keyboard.ino`，选择目标 ESP32-S3 开发板及正确的 USB/串口设置，然后编译、上传。
4. 若要保留槽位选择和配对信息，不要启用 **Erase All Flash Before Sketch Upload**。
5. 串口波特率为 115200；启动日志会显示当前槽位和该槽位生成的 BLE 地址。

### 配置

项目硬件引脚、槽位名称、按键时长、LED 闪烁间隔、电池 ADC 和分压校准参数集中在 `Config.h`。电池默认使用 GPIO 1、100 kΩ / 100 kΩ 分压参数，并每 30 秒采样；请按实际电路修改分压和校准值。

`BLE_IDLE_TIMEOUT_MS` 配置进入 5 分钟空闲亮度模式的时间；`DEEP_SLEEP_AFTER_IDLE_MS` 配置空闲模式开始后多久进入深度睡眠（默认 15 分钟）。`DEEP_SLEEP_WAKE_PIN` 为有符号 GPIO 配置：`0` 表示不使用 GPIO 唤醒（仅 RST/EN 可重启），负数表示对应 GPIO 低电平唤醒，正数表示对应 GPIO 高电平唤醒。默认值为 `-BUTTON_PIN`，即 GPIO4 低电平唤醒。ESP32-S3 仅 GPIO0-21 支持此 RTC 唤醒方式；GPIO0 被 `0` 保留为禁用值，且不能选择 LED 或电池 ADC 引脚。GPIO4 上现有按键为低电平有效；使用高电平唤醒请选用独立 GPIO 并按触发电平连接。

### 主要代码

| 文件 | 职责 |
| --- | --- |
| `USB_BLE_Keyboard.ino` | 初始化各模块并协调主循环。 |
| `USBManager.cpp/.h` | USB Host 键盘驱动、报告队列及拔出处理。 |
| `BLEManager.cpp/.h` | BLE HID 服务、槽位地址、广播、连接安全、配对持久化和槽位切换。 |
| `BLEReportManager.cpp/.h` | BLE HID 输入报告发送、重试、释放报告及空闲状态跟踪。 |
| `ButtonManager.cpp/.h` | 按键消抖、短按/长按/全清事件识别。 |
| `LEDManager.cpp/.h` | 当前槽位状态、闪烁节奏、空闲亮度和清除提示。 |
| `BatteryManager.cpp/.h` | ADC 电压采样、校准及电量百分比换算。 |
| `KeyboardReport.h` | 8 字节 USB/BLE 键盘输入报告结构。 |
| `Config.h` | 项目硬件与行为参数。 |

## English

This project runs on an ESP32-S3. It reads a USB HID keyboard through USB Host and forwards its input as BLE HID keyboard reports. The firmware provides three independently paired BLE slots, status LEDs, a control button, and battery-level reporting.

### Features

- Converts USB keyboard reports into BLE HID keyboard reports.
- Provides three independent BLE slots named `ESP32-BLE-1`, `ESP32-BLE-2`, and `ESP32-BLE-3`.
- Each slot stores its associated peer address, and NimBLE stores the host's BLE bond. A paired slot uses directed connectable advertising addressed to that peer; other devices cannot connect through that directed advertisement.
- An unpaired slot uses open connectable advertising for pairing.
- Security authentication failures or timeouts disconnect and retry with the saved bond instead of deleting pairing data. If the bond is invalid, clear the pairing on both the device and host before pairing again.
- Sends BLE HID reports only after the connection is encrypted and the host subscribes to the input report.
- Reports battery level through the BLE HID Battery Service.
- On USB keyboard removal, clears queued input and schedules a key-release report to avoid leaving keys logically pressed.
- Retains the existing 5-minute idle mode, then enters deep sleep after a further 15 minutes of continuous idle. The wake source is selected with `DEEP_SLEEP_WAKE_PIN`.

> Whether a directed advertisement appears in a scanner depends on the scanner. The firmware targets the saved peer and also validates the peer address in its connection callback; it does not guarantee that other scanners can never detect any radio packet.

### Button controls

The button is connected to `BUTTON_PIN` (GPIO 4 by default), configured with the internal pull-up and active-low input.

| Action | Behavior |
| --- | --- |
| Short press (under 2 seconds) | Switches to the next BLE slot. |
| Long press (at least 2 seconds and up to 5 seconds inclusive) | On release, clears pairing data for the slot that was active when the button was pressed. The LED shows clear feedback while held. |
| Hold for over 5 seconds | Requests clearing pairing data for all slots as soon as the threshold is reached; releasing the button is not required. |

Button input is debounced. The slot is captured at press time, so the clear target does not change while the button is held.

### LED indicators

Normally, only the selected slot's LED indicates connection state; clearing all pairings flashes all three LEDs. The default LED pins are GPIO 21, 47, and 48; the LEDs are active-low.

| State | Behavior |
| --- | --- |
| Connected | Solid. The BLE connection state is shown immediately; keyboard reports still wait for encryption and HID subscription. |
| Unpaired / open pairing | Slow blink, toggling every 700 ms. |
| Paired / waiting to reconnect | Medium blink, toggling every 260 ms. |
| Unexpected disconnect of a paired peer | Fast blink while advertising recovery is attempted, toggling every 120 ms. |
| Pairing-clear feedback | Toggles every 60 ms for 800 ms. Clearing one slot flashes its LED; clearing all slots flashes all three. |

After 5 minutes without USB keyboard activity, LED brightness is reduced. USB keyboard input or a physical button action exits the dimmed idle mode.

After a further 15 minutes of continuous idle, the ESP32-S3 enters deep sleep, turns off and holds the LEDs off, and drops the BLE connection. The wake GPIO is configured by `DEEP_SLEEP_WAKE_PIN`; the board's RST/EN button can always hardware-reset it. USB keyboard and BLE services are initialized again after wake, while saved pairing data remains intact. The USB keyboard itself cannot wake the device from deep sleep.

### Slots, addresses, and pairing data

- The selected slot is stored in ESP32 NVS under the `blekbd` namespace.
- Each slot's peer-address metadata is stored in NVS; NimBLE bond keys are used for secure connections.
- The ESP32 eFuse base MAC is used to derive a stable, distinct static random BLE address for each slot. A normal firmware upload therefore does not change the address for the same chip and slot.
- Enabling **Erase All Flash Before Sketch Upload** erases NVS and bond data. The device forgets its pairings and must be paired again; the eFuse MAC is not erased.

### Build and upload

1. Use an Arduino-ESP32 environment and hardware setup that support ESP32-S3 USB Host.
2. Install a NimBLE-Arduino version compatible with the APIs used by this project, and the USB Host HID Keyboard library that provides `USBHostHIDKeyboard.h`.
3. Open `USB_BLE_Keyboard.ino`, select the target ESP32-S3 board and appropriate USB/serial settings, then build and upload.
4. To retain slot selection and pairing data, do not enable **Erase All Flash Before Sketch Upload**.
5. The serial log uses 115200 baud and reports the active slot and its derived BLE address at startup.

### Configuration

Hardware pins, slot names, button timings, LED blink intervals, and battery ADC/divider calibration are defined in `Config.h`. The defaults use GPIO 1 for battery sensing, a 100 kΩ / 100 kΩ divider, and a 30-second sampling interval. Adjust the divider and calibration values to match the actual circuit.

`BLE_IDLE_TIMEOUT_MS` controls the 5-minute dimmed idle mode. `DEEP_SLEEP_AFTER_IDLE_MS` controls the additional time spent idle before deep sleep (15 minutes by default). `DEEP_SLEEP_WAKE_PIN` is a signed GPIO setting: `0` disables GPIO wake (RST/EN only), a negative number selects low-level wake on that GPIO, and a positive number selects high-level wake. The default is `-BUTTON_PIN` (GPIO4, active low). ESP32-S3 RTC wake supports GPIO0-21; GPIO0 is reserved as the disabled value, and LED or battery ADC pins cannot be selected. The existing GPIO4 button is active-low; use a separate pin for high-level wake and wire it accordingly.

### Source files

| File | Responsibility |
| --- | --- |
| `USB_BLE_Keyboard.ino` | Initializes modules and coordinates the main loop. |
| `USBManager.cpp/.h` | USB Host keyboard driver, report queue, and unplug handling. |
| `BLEManager.cpp/.h` | BLE HID service, slot addresses, advertising, connection security, pairing persistence, and slot switching. |
| `BLEReportManager.cpp/.h` | BLE HID input delivery, retries, release reports, and idle tracking. |
| `ButtonManager.cpp/.h` | Debouncing and short/long/full-reset event detection. |
| `LEDManager.cpp/.h` | Slot status, blink timing, idle brightness, and clear feedback. |
| `BatteryManager.cpp/.h` | ADC sampling, voltage calibration, and percentage conversion. |
| `KeyboardReport.h` | The 8-byte USB/BLE keyboard input report structure. |
| `Config.h` | Hardware and behavior configuration. |
