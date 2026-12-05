# 手环界面 v8 Windows 仿真

`ui_sim.exe` 提供 Win32 交互窗口，`ui_sim_tests.exe` 在离屏显示器上运行场景。两者共用 `sim::Fixture`，编译同一套 `UiService`、页面、`UiBridge` 和业务服务。夹具提供 800×480 的 LVGL 显示器、指针输入、虚拟时钟与背光调用探针。

## 1. 构建和运行

需要 Windows x64、Visual Studio 2022（C++ 桌面开发）、CMake 3.20+ 和 LVGL 9.2.x 源码。窗口使用 Win32/GDI，无需 SDL2。在仓库根目录执行：

```powershell
# 配置、编译并运行离屏场景
powershell -ExecutionPolicy Bypass -File sim/build.ps1

# 构建并打开交互窗口。省略 -SkipTests 则先跑离屏场景
powershell -ExecutionPolicy Bypass -File sim/build.ps1 -Gui -SkipTests
```

脚本默认构建 `Release`，优先使用 `sim/third_party/lvgl`，缺失时尝试从 `managed_components/lvgl__lvgl` 准备本地副本。也可以单独准备 LVGL 并手动构建：

```powershell
git clone --branch v9.2.2 --depth 1 https://github.com/lvgl/lvgl.git sim/third_party/lvgl
cmake -S sim -B sim/build -G "Visual Studio 17 2022" -A x64
cmake --build sim/build --config Release -j 8
$env:SIM_OUT_DIR = "sim/out"
.\sim\build\bin\Release\ui_sim_tests.exe
.\sim\build\bin\Release\ui_sim.exe 3
```

直接配置 CMake 时，可用 `-DLVGL_ROOT=<LVGL 源码绝对路径>` 指定源码，否则依次查找上述本地目录和 `managed_components/lvgl__lvgl`。离屏程序以退出码 `0` 表示断言全通过，`1` 表示断言失败，`2` 表示夹具初始化失败。

## 2. 交互操作

| 输入 | 行为 |
| --- | --- |
| `1`–`6`（含数字小键盘） | 调用 `requestPage()` 直达表盘、运动、心率血氧、体温、久坐、设置。弹窗锁定期间不切页 |
| `L` | 注入 `KeyLong`，切换仿真背光状态 |
| `V` | 注入 `KeyVeryLong`，导航未锁定时回表盘 |
| `A` | 注入久坐提醒（45 分钟），倒计时 60 秒 |
| `F` | 注入跌倒弹窗，倒计时 15 秒 |
| `S` | 累加 100 步的仿真增量，步数、里程、热量和本周最后一格随快照更新 |
| `Esc` | 退出 |

交互程序可带一个 `0`–`5` 的初始页参数（上例 `3` 为体温页）。窗口标题与运行中的数字键使用 `1`–`6`。业务事件 `KeyShort` 仍按六页顺序循环，离屏场景另有覆盖。鼠标位置从窗口客户区缩放到 800×480，经 LVGL 命中实际按钮和弹窗。底部页点只显示当前导航位置。

在「设置 → 主题配色」点击对应按钮，可直接选深夜青、莫兰迪暮色、赛博紫、森林墨、暖沙、奶娃。当前主题名与选中按钮同步变化，奶娃表盘有小青蛙。按钮先提交请求，等 `tick()` 确认过渡结束且没有可见弹窗后，再重建页面并保留当前页。普通切页淡入目标时长为 260 ms，页点和弹窗动效常量为 220 ms。详见 [UI API](ui-api.md#12-配色与动效)。

## 3. 仿真时钟和截图

业务 `UiBridge::tick(nowMs, ...)` 与 LVGL 的 `lv_tick_set_cb` 读取同一个 `sim::Clock`。交互窗口用 `steady_clock` 计算经过时间，遇到超过 1 秒的间隔时用 `skipTime()` 跳进。表盘的实时时间源仍是 `std::time(nullptr)`。需要固定表盘时间时，在注入的 `Model` 中指定 `epochSec`。

| 夹具方法 | 行为 |
| --- | --- |
| `step()` | 用当前时刻处理业务、跑 LVGL 定时器并刷新，不推进虚拟时间 |
| `advance(ms)` | 按不超过 16 ms 的小步同时推进两套逻辑，最后刷新 |
| `skipTime(ms)` | 一次跳进两个时钟，再执行 `step()` |
| `settle()` | 执行 `step()` 后推进 640 ms，让常规过渡到达最终帧。这段时间也计入告警倒计时 |
| `setModel(model)` / `clearModelOverride()` | 持续注入整帧快照，清除后恢复服务快照。注入期间 `stepBonus` 不叠加到注入值 |
| `capture(name)` | 将最近一次渲染后的帧缓冲写入 PNG。不会推进时间、跑动画或主动刷新 |

Win32 窗口用 `StretchDIBits` 绘制同一块 800×480 ARGB8888 缓冲区，PNG 也从该缓冲区编码。需要最终帧时先 `settle()` 再 `capture()`，场景辅助函数 `captureFinal()` 就按这个顺序执行。若直接调用 `capture()`，输出会保留当下的动画帧。

使用 `sim/build.ps1` 时截图目录默认为仓库内的 `sim/out`，可传 `-OutDir`。直接运行测试程序时，默认目录是当前工作目录下的 `out`，可设置 `SIM_OUT_DIR`。

## 4. 离屏场景覆盖

以下是 `sim/src/sim_scenarios.cpp` 中 12 个场景的检查项与预定文件名。

| 场景 | 检查项 | PNG 文件 |
| --- | --- | --- |
| `Boot` | 开机表盘和电量 | `s1_boot_watch.png` |
| `Paging` | `KeyShort` 循环经过六页后回表盘 | `s12_sport.png` 至 `s16_settings.png` |
| `Keys` | 长按背光开关、超长按回表盘 | — |
| `SedentaryAlert` | 久坐触发弹窗并锁定导航 | `s2_sedentary_alert.png` |
| `StandUp`、`Snooze` | 按实际按钮后关闭弹窗、解锁导航 | — |
| `FallTimeout` | 跌倒弹窗文案及 15 秒解锁边界 | `s3_fall_alert.png` |
| `ModelRender` | 渲染注入步数及未启用的心率页 | `s4_watch_steps.png`、`s5_heart_disabled.png` |
| `EventStorm` | 事件入队溢出计数、导航状态合法 | — |
| `Palette` | 直接换肤、延迟处理、六套主题的表盘 | `s7_palette_midnight.png` 至 `s11_palette_sand.png`、`s17_palette_naiwa.png` |
| `Fonts` | 当前设置页中使用 CJK 字体的标签字形 | `s6_font_panel.png` |
| `Fixture` | 数字键直达和非法数字、模态锁、时钟同步、仿真步数和背光、PNG 与缓冲区像素一致 | `s18_same_frame.png` |

逐页截图中，`s1_boot_watch.png` 是表盘，`s12_sport.png` 至 `s16_settings.png` 依次是运动、心率血氧、体温、久坐、设置。`Fixture` 场景还检查截图前后时钟和缓冲区保持原值，并比较 PNG 与缓冲区的 RGB 像素。

## 5. 中文字库

改动界面文案后，先在 `tools/font_symbols.txt` 补足字符，再重新生成字库和配置 CMake。生成脚本读取显式字符表，中文默认用 Windows 等线 `Deng.ttf`，数字默认用 `bahnschrift.ttf`，可用 `-CnFont` 和 `-NumFont` 更换单体字体。`-ChineseOnly` 只重生成中文字体。

```powershell
npm install -g lv_font_conv@1.5.3
powershell -ExecutionPolicy Bypass -File tools/gen_font_subset.ps1
python tools/check_font_glyphs.py
```

需要 Node 和 `lv_font_conv`：

```powershell
npm install -g lv_font_conv
```

脚本读 `tools/font_symbols.txt`（界面里出现的全部汉字），生成 5 个字库到
`components/hb_ui/src/fonts/`：

| 文件 | 用途 | 字号 |
| --- | --- | --- |
| `hb_font_cn_16.c` | 状态栏、次要说明 | 16 px，bpp4 |
| `hb_font_cn_20.c` | 正文、列表 | 20 px，bpp4 |
| `hb_font_cn_26.c` | 卡片标题 | 26 px，bpp4 |
| `hb_font_num_48.c` | 步数、心率 | 48 px，bpp4 |
| `hb_font_num_112.c` | 表盘大数字 | 112 px，bpp2 |

合计约 **712 KB**（`112` 用 bpp2 是为了压体积，大字号不缺抗锯齿）。

### 5.3 字体从哪来

默认用系统字体：中文 `C:\Windows\Fonts\Deng.ttf`（等线），数字 `C:\Windows\Fonts\consola.ttf`（等宽）。
脚本参数可以换：

```powershell
powershell -File tools/gen_font_subset.ps1 -CnFont "C:\Windows\Fonts\simhei.ttf" -NumFont "C:\Windows\Fonts\consola.ttf"
```

> **`msyh.ttc` 不能用**：它是 TTC 字体集合，lv_font_conv 报
> `Unsupported OpenType signature ttcf`。要用微软雅黑请先在系统里导出单体 TTF。

### 5.4 怎么进构建

两个 CMake 都做了自动处理，字库在就编、不在就跳过：

- `sim/CMakeLists.txt`：`file(GLOB .../hb_ui/src/fonts/*.c)`，有文件时定义宏 `HB_UI_HAS_CN_FONT=1`（只对仿真目标）。
- `components/hb_ui/CMakeLists.txt`：同样 glob，有文件时把 `.c` 加进 `SRCS` 并对 `hb_ui` 定义 `HB_UI_HAS_CN_FONT=1`（`PUBLIC`，`hb_app` 也看得到）。

`components/hb_ui/include/ui/fonts.h` 里，宏为 1 时用 `hb_font_cn_*`，为 0 时回退 Montserrat——
所以**没生成字库也不会编译失败**，只是中文显示成方框。

生成完字库后，固件和仿真都要重新构建一次（CMake 配置会被 glob 结果改变）。

### 5.5 新增了中文文案怎么办

1. 把新字补进 `tools/font_symbols.txt`（一个文件里所有的汉字，去重）。
2. 重跑 `tools/gen_font_subset.ps1`。
3. 重编仿真，跑 `ui_sim_tests.exe`——`fonts` 场景会告诉你有没有漏。

`python tools/check_ui_deps.py` 也会核对“源码里出现的中文是否都在符号表里”，
提交前跑一次能少一次返工。

---

## 6. 常见故障

| 现象 | 原因 | 处理 |
| --- | --- | --- |
| `LVGL not found ...` | `managed_components` 里没有 LVGL | 先 `idf.py build`，或按第 1 节手动 clone |
| `error C1189: LV_OS_WINDOWS is required` | `lv_conf.h` 里 `LV_USE_WINDOWS 1` 但没给 `LV_USE_OS` | 本仓库已配好 `LV_USE_OS LV_OS_WINDOWS`；自己改 lv_conf 时别漏 |
| 窗口一片白、日志 `No draw buffer` | 用了 LVGL 自带 `lv_windows_create_display` | 本项目已改为自绘 Win32 窗口 + `StretchDIBits`，不走那条路 |
| 中文全是方框 | 字库没生成或宏没开 | 跑 `gen_font_subset.ps1`，确认 `components/hb_ui/src/fonts/` 有 5 个 `.c` |
| 编译特别慢（10 min+） | MSBuild 默认串行编 LVGL | `cmake --build ... -j 8` |
| `windows.h` 里一堆 `min/max` 报错 | 没定义 `NOMINMAX` | 本项目 CMake 已加；新加文件时别在 `windows.h` 前 include STL |
| 改了 `lv_conf.h` 后行为没变 | LVGL 目标没重编 | 删 `sim/build` 重新配置 |
| 截图里两张屏叠在一起 | 180 ms 淡入没走完 | `capture()` 已经先推 20 帧动画；自己写截图逻辑时记得照做 |

---

## 7. 这套仿真测不到什么

要如实说明，别把仿真当验收：

- **真实触摸**：GT9147 的坐标、镜像、校准都不在仿真里，那是角色 C 的驱动。
- **真实背光**：`BacklightPort` 在仿真里只记录调用，不驱动 GPIO/PWM。
- **帧率与内存**：PC 上跑的 FPS 和 ESP32-S3 的 PSRAM 带宽无关；M8 的帧率验收必须在真机上做。
- **RGB 时序**：黑屏、偏色、撕裂这类问题只有真屏能暴露。
- **传感器数据**：仿真里的步数、久坐是注入的，算法正确性归角色 D。

仿真能保证的是：**页面布局、中文、导航、按键语义、弹窗状态机、事件队列**这些纯逻辑与绘制层面的东西，
在烧板子之前就已经是对的。

## 7. 动效与换肤（2026-11 起）

仿真里能直接验证这两件"看得见"的改动：

| 操作 | 现象 |
| --- | --- |
| 设置页 → 主题配色 → 切换 | 整屏换色（5 套预设循环：深夜青/莫兰迪暮色/赛博紫/森林墨/暖沙浅色），底部页点滑块弹簧滑动 |
| 任意切页 | 页点滑块带过冲地滑到新位置，约 220 ms |
| 久坐/跌倒弹窗弹出 | 卡片从 92% 弹到 100%（220 ms），带轻微过冲；遮罩不透明度随配色变化 |
| 表盘步数刷新 | 数值直接落值（数字滚动动画留到 W3，避免仿真里与 1 s 刷新打架） |

配色只替换 `ui/palette.h` 里的令牌，页面代码一行都不用改；这就是 `Ink` 抽象的意义。

### 7.1 鼠标/触摸

交互窗口现在挂了一个 LVGL 指针 indev：窗口客户区坐标会按 800×480 缩放映射，
所以点按钮、点弹窗、点页点都是真实链路（`LV_EVENT_CLICKED` → 页面回调），
不再靠按数字键模拟。窗口被放大/缩小时坐标依然对得上。

按住左键横拖等同手指滑动：左滑下一页、右滑上一页（弹窗期间无效）。
它走的是 LVGL 的 `LV_EVENT_GESTURE`，和烧到板子上的代码完全同一条链路，
所以**新加滑动逻辑先在仿真里拖一遍，再去烧板**。

### 7.2 新增截图

`scenarioPalette` 会额外产出 5 张配色截图（s7–s11），加上原来的 6 张，
一共 11 张，都在 `sim/out/` 下，可直接贴进实验报告。

## 11. 逐页走查与截图（v7）

测试程序现在会为六个页面各留一张 800×480 截图（`out/s12_sport.png` … `out/s16_settings.png`），
加上开机、久坐弹窗、跌倒弹窗、五套配色、字库面板，共 16 张。

想手动逐页看，可以让窗口直接停在某一页（参数是 0–5）：

```powershell
.\build\bin\Release\ui_sim.exe 3      # 0 表盘 / 1 运动 / 2 心率血氧 / 3 体温 / 4 久坐 / 5 设置
```

键位不变：`1`–`6` 切页、`L` 长按（背光）、`V` 超长按（回表盘）、`A` 久坐提醒、
`F` 跌倒弹窗、`S` 步数 +100、`Esc` 退出；鼠标可直接点按钮。

## 6. 验证范围

仿真覆盖主机上的页面绘制、导航、触发与关闭弹窗、事件分发和截图。触控面板校准、GPIO/PWM 背光、RGB 时序、板上帧率和内存占用、实际传感器数据链路需由相应的整机验证覆盖。
