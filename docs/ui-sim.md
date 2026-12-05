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

生成目录为 `components/hb_ui/src/fonts/`，包括 16/20/26 px 中文字库和 48/112 px 数字字库。固件与仿真各自用 CMake 收集目录中的 `.c` 文件，并设置 `HB_UI_HAS_CN_FONT`。`tools/check_font_glyphs.py` 从页面与部分 UI 源文件提取所需字符，检查生成字库的字形和代表性文案宽度。设置页 `Fonts` 场景则检查该页当前标签的 CJK 字形。

## 6. 验证范围

仿真覆盖主机上的页面绘制、导航、触发与关闭弹窗、事件分发和截图。触控面板校准、GPIO/PWM 背光、RGB 时序、板上帧率和内存占用、实际传感器数据链路需由相应的整机验证覆盖。
