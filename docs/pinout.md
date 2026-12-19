# 引脚与接线

> **当前根目录固件实际装的是 RGB 屏 + GT9xxx，不是下面方案 A 的 SPI 屏。** 方案 A 表保留作课程参考，不能照着接当前实物。
> RGB 屏实际引脚以 `components/hb_bsp/RGBLCD/rgblcd.h` 为准：例如 GPIO4 已是 `LCD_DE`、GPIO5 已是 `LCD_PCLK`，所以方案 A 里的“按键 GPIO4 / 马达 GPIO5”都被屏占用。当前马达用 GPIO19，接线与配置见第 5 节。

---

## 1. 主控资源

| 资源 | 分配 | 说明 |
| --- | --- | --- |
| 主控 | ESP32-S3-WROOM-1 N16R8 | 16 MB Flash，8 MB Octal PSRAM |
| I2C0 | SDA=GPIO8，SCL=GPIO9 | 400 kHz，4.7 kΩ 上拉 |
| SPI2 | SCK=12，MOSI=11，CS=10，DC=14，RST=15，BL=16 | 仅 SPI 屏方案 |
| 按键（仅方案 A） | GPIO4 | 当前 RGB 屏把 GPIO4 用作 LCD_DE，不能用 |
| 马达（当前根固件） | GPIO19 | LEDC 10 kHz / 10 bit，经低边开关驱动；USB Serial/JTAG 必须关闭 |
| 触摸 | INT=17，RST=18 | FT6236（0x38）或 GT9xxx |
| USB | GPIO19/20 | 原生 USB Serial/JTAG |

### 必须避开的引脚

| 引脚 | 原因 |
| --- | --- |
| GPIO0 / 3 / 45 / 46 | 启动 strapping，上电电平决定启动模式 |
| GPIO33–37 | N16R8 的八线 PSRAM 占用 |
| GPIO19 / 20 | 原生 USB |
| GPIO43 / 44 | UART0 日志 |

---

## 2. 方案 A：SPI 屏 + FT6236（文档方案）

| 信号 | 引脚 | 连接对象 | 备注 |
| --- | --- | --- | --- |
| SDA | GPIO8 | MPU6050 / MAX30102 / TMP117 / FT6236 | 共用 I2C0（仅方案 A） |
| SCL | GPIO9 | 同上 | 400 kHz |
| SCK | GPIO12 | 屏 SCK | 串联 22 Ω 抑制过冲 |
| MOSI | GPIO11 | 屏 SDA | 单向，无需 MISO |
| CS | GPIO10 | 屏 CS | 低有效 |
| DC | GPIO14 | 屏 DC/RS | 命令/数据 |
| RST | GPIO15 | 屏 RESET | 低有效，上电延时 10 ms |
| BL | GPIO16 | 背光 EN | LEDC 20 kHz |
| INT | GPIO17 | FT6236 INT | 下降沿 |
| RST | GPIO18 | FT6236 RST | 低有效 |

I2C 地址：MPU6050 `0x68`（AD0 接地）、MAX30102 `0x57`、TMP117 `0x48`（ADD0 接地）、FT6236 `0x38`。

---

## 3. 方案 B：RGB 屏 + GT9xxx（随附套装）

- 显示：`esp_lcd_panel_rgb`，需要 HSYNC/VSYNC/DE/PCLK + 16 位数据线。根固件实际使用 `components/hb_bsp/RGBLCD/rgblcd.h` 的引脚（例如 PCLK=GPIO5、DE=GPIO4），不要套用方案 A。
- 触摸：GT9147/GT911/GT1151，地址 `0x14` 或 `0x5D`（由复位时序决定）。
- IO 扩展：XL9555（I2C）负责背光、复位等控制。
- 参考代码：`esp32/1，标准例程-IDF(v5.3.x)/23_rgb`、`esp32/4，扩展例程-IDF版/4，LVGL例程/01_lvgl_transplant`。

> 如果选方案 B，`docs/protocol.md` 与业务代码不受影响，只需要替换 `hb_driver` 的显示/触摸实现，并在 `hb_hal` 增加 RGB 面板初始化。

---

## 4. 电源

| 项目 | 参数 |
| --- | --- |
| 输入 | USB-C 5 V，经 ESD 与 1 A 保险丝 |
| 降压 | MP1584EN → 3.3 V / 2 A（不建议 AMS1117，600 mA 时约 1 W 发热） |
| 典型电流 | 约 250 mA |
| 峰值电流 | 约 600 mA（Wi-Fi + 马达 + 背光） |
| 电池 | 无；电量固定显示 100% |

去耦：3.3 V 入口 100 µF 电解 + 10 µF + 0.1 µF；马达电源单独 100 µF。

---

## 5. 马达驱动

**当前根固件：GPIO19，LEDC 低速模式定时器 0 / 通道 0，10 kHz / 10 bit。** 驱动在 `components/hb_bsp/VIB/`，总项目不再引用 EGG 文件夹。

```text
GPIO19 ──1 kΩ──┐
               │ 基极/栅极（S8050 NPN 或 N-MOS 低边开关）
3.3 V ── 马达 ── 集电极/漏极
               │
GND ─────────── 发射极/源极
基极/栅极对地 10 kΩ 下拉；马达两端反并联 1N4148（阴极接 3.3 V）
```

GPIO19 同时是 USB D−。根工程的 `sdkconfig` 与 `sdkconfig.defaults` 已设置 `ESP_CONSOLE_SECONDARY_NONE=y` 并关闭 `USJ_ENABLE_USB_SERIAL_JTAG`，日志仍走 UART0。若改回任何 USB Serial/JTAG 控制台或模块，驱动会编译报错，必须先改马达引脚。

行为约定：

- 档位 `0/1/2/3` 映射到占空比 `0/35/70/100%`；上电全速自检 **300 ms**。
- 设置页按 `+`/`-` 实际改档后，按新强度振 **150 ms** 自动停；`0` 档立即停，界面定时刷新不会误触发。
- 进入久坐 `Alerting`：每个循环两次 **250 ms** 脉冲，中间停 **150 ms**，然后停 **1800 ms** 再循环，强度跟随设置档位。
- 起身、稍后、自动超时、计入 30 步活动、摘下或免打扰等任一方式离开 `Alerting` 后立即停振并取消当前节奏，`AlertCleared` 同时关闭久坐弹窗；`0` 档只保留弹窗不震动。

马达远离 IMU，中间加泡棉。板载 `StepDetector` 打开屏蔽时长 0.30 s；每帧检测到马达正在输出就续期，覆盖震动期间及停振后约 300 ms，避免马达把自己震成一步。

---

## 6. 上电检查清单

1. 断电，万用表蜂鸣档测 3.3 V 与 GND **不短路**；
2. 上电，3.3 V 在 3.25–3.35 V；
3. I2C 扫描依次出现 `0x38`、`0x48`、`0x57`、`0x68`；
4. 背光点亮但无图像 → 查 CS/DC/RST、SPI 模式、字节序；
5. 触摸坐标偏移 → 查分辨率映射与旋转；
6. 马达不震 → 查 MOSFET 方向、PWM 通道、GPIO 复用。
