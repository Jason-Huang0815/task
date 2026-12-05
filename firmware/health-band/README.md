# ESP32-S3 智能健康手环 · LVGL 界面工程（02_health_band_ui）

基于正点原子 ESP32-S3 开发板 + 4.3 寸 RGB 触摸屏，实现《ESP32-S3 智能健康手环课程设计方案》
第 3.3.4 / 3.5.6 / 4.7 节要求的**六页可切换界面 + 弹窗**，数据暂用测试数据，
并为 MPU6050 / MAX30102 / TMP117 三颗传感器预留了写入接口。

## 与团队代码的关系

本目录是后续界面开发的 ESP-IDF 工程入口。在 VS Code 用「文件 → 打开文件夹」打开 `firmware/health-band`，使用 ESP-IDF v5.3.5。老师提供的板卡和 LVGL 配置已保存到 `sdkconfig.defaults`，第一次编译时 ESP-IDF 会据此生成 `sdkconfig`。

改页面布局、文字和按钮时，进入 `main/APP/ui/ui_page_*.c` 或 `ui_watchface.c`。滑动切页和定时刷新在 `ui_app.c`，屏幕和触摸驱动在 `components/BSP/`。原项目的传感器驱动和计步算法可以继续从仓库根目录的 `components/hb_driver/` 和 `components/hb_service/` 复用。`app_data.h` 支持 C 和 C++ 调用，供采样任务将算法结果写入界面数据层。

当前界面运行演示数据。旧采样固件使用 GPIO38 作 SDA、GPIO39 作 SCL，课程框架在这两个引脚上接了触摸屏（GPIO39 为 SDA，GPIO38 为 SCL）。旧项目文档中的 GPIO8、GPIO9 在此框架里也用作 RGB 屏数据线。接入真实传感器前，要根据板卡接线确认共用总线或可用引脚。

---

## 1. 功能一览

| 页面 | 内容 | 数据 |
| --- | --- | --- |
| 表盘 | 时间、日期、步数、心率、体温 | 测试数据 |
| 运动 | 步数环形进度、约距离、约热量、活跃时长、近 7 天柱状图 | 测试数据 |
| 心率血氧 | 心率大数字、SpO₂、信号质量条、PPG 波形、立即测量/取消 | 测试数据 |
| 体温 | 当前温度、静息基线、偏差、24 小时趋势 | 测试数据 |
| 久坐 | 已坐时长环形进度、距提醒倒计时、立即起身/稍后 10 分钟 | 测试数据 |
| 设置 | 亮度、久坐阈值、震动强度、抬腕亮屏、同步间隔、恢复出厂、久坐提醒测试 | — |

交互：**左右滑动**切页 / 底部 **‹ ›** 箭头切页 / 底部页点指示当前页；
久坐到达阈值自动弹出**模态提醒弹窗**（60 s 无操作自动"稍后"）。

---

## 2. 目录结构

```
02_health_band_ui/
├── components/BSP/            原厂板级驱动(LED / IIC / XL9555 / RGBLCD / TOUCH)
├── docs/
│   ├── 01_关键函数说明.md      数据层、界面框架、主题、弹窗、六个页面的实现说明
│   └── 02_界面操作说明.md      界面布局、操作方式、演示时间线、验收自检表
├── tools/gen_font.py          中文字库生成脚本
├── main/
│   ├── main.c                 app_main → lvgl_demo()
│   └── APP/
│       ├── lvgl_demo.c        LVGL 移植层(显示/触摸/时基/主循环)
│       └── ui/
│           ├── ui_theme.*     配色、字体、缩放、控件封装
│           ├── app_data.*     数据模型 + 传感器接口 + 测试数据
│           ├── ui_page.h      页面统一接口
│           ├── ui_app.*       状态栏、页点、切页、刷新调度
│           ├── ui_watchface.c / ui_page_sport.c / ui_page_hr.c
│           ├── ui_page_temp.c / ui_page_sedentary.c / ui_page_settings.c
│           ├── ui_popup.*     久坐提醒、二次确认
│           ├── lv_font_cn_20.c 生成的中文字库(800×480 用)
│           └── lv_font_cn_16.c 生成的中文字库(480×272 用)
└── sdkconfig.defaults         LVGL 字库、PSRAM、分区等默认参数
```

---

## 3. 编译与烧录

在本目录的 ESP-IDF 终端执行，烧录时将 `COMx` 换成开发板的实际串口号。

```powershell
idf.py -B build/idf build
idf.py -B build/idf -p COMx flash monitor
```

已验证：ESP-IDF v5.3.5 + LVGL 8.4.0，`idf.py build` **0 error / 0 warning**，
固件 `lvgl.bin` 约 **785 KB**，factory 分区（1984 KB）剩余 **60%**。

界面布局严格对照设计文档图 16 / 17 / 18：无顶部标题栏、标题在页面左上角、右上角电量、
112 px 大号数字、环形进度、胶囊标签、底部 6 个页点；久坐弹窗为琥珀描边卡片。

串口上会打印两行自检信息，便于排查问题：

```
I (xxx) health_band: screen 800x480, scale 1.00, cn font 20 px
I (xxx) health_band: LVGL heap: 41% used, free 75000 B, biggest 73000 B
```

> 若界面新增了汉字，需要先执行 `python tools/gen_font.py` 重新生成字库，
> 再 `idf.py reconfigure build`（新文件要重新 configure 才会进入编译）。

---

## 4. 接入真实传感器

1. 在采集任务里调用 `app_data_set_*()` 写入数据（接口见《关键函数说明》2.3 节）；
2. 调用 `app_data_demo_set_enabled(false)` 关掉测试数据；
3. 界面代码**不用改**，它通过 `app_data_snapshot()` 取数据。

| 传感器 | 频率 | 写入接口 |
| --- | --- | --- |
| MPU6050 | 50 Hz | `app_data_set_steps()` / `app_data_set_active_min()` |
| MAX30102 | 100 Hz | `app_data_set_heart_rate()` / `app_data_set_spo2()` |
| TMP117 | 1 Hz | `app_data_set_body_temp()` |

---

## 5. 已知限制（按课程设计范围）

- 电量固定显示 100%，不做电池与充电管理；
- 抬腕亮屏、震动强度、亮度只保存状态，未联动真实硬件（需要背光 PWM 与马达驱动）；
- 中文使用 16 px 和 20 px 子集字库，大数字使用 64 px 和 112 px 字库。新增中文文案时要确认字库包含对应汉字；
- 心率/血氧/体温为测试数据，不是医疗数值。

---

## 6. 文档

- [关键函数说明](docs/01_关键函数说明.md)
- [界面操作说明](docs/02_界面操作说明.md)
