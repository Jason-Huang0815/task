# 手环端 UI 性能与双核优化说明（角色 E）

> 适用范围：当前远端 `main`（`5c137fb`，2026-12-19 团队历史重写后的版本）之上的 `perf/ui-framerate` 分支。团队更新后，本分支用
> `git rebase --onto origin/main 7a4b31f perf/ui-framerate` 只重放本人原四个提交，并适配上游新的应用装配接口。当前线性提交为
> `010b7ca`（性能）→ `114b7b6`（I2C 修复）→ `ebb716f`（上板取证记录）→ `a52ad4f`（旧对齐记录），其上为本轮适配与文档提交。
> 早先在旧 `main@7a4b31f` 上的 rebase 记录（`c64fce6` 等）保留在第 8.5 节，仅作历史，不代表当前分支。
>
> 验证环境：Windows 主机 + ESP-IDF v5.4.4 + 目标 `esp32s3`；MSVC + LVGL 9.2.2 仿真工程。
> 状态标记：**【源码】**＝从仓库或依赖源码读到；**【实测】**＝本机真实跑出的结果；**【待上板】**＝需要开发板和串口日志，本文不提前宣称达到某帧率。

## 1. 先给结论

1. **芯片确实是双核**：ESP32-S3 是 Xtensa LX7 双核，本工程生成的 `sdkconfig` 为 `CONFIG_IDF_TARGET="esp32s3"`、240 MHz，且没有开启 `CONFIG_FREERTOS_UNICORE`。
2. **但当前固件并非“只用一个核”**：IMU 50 Hz 采样任务固定在 core 1（优先级 1）；上游新 `main@5c137fb` 已移除旧 `main/temp_sample.cpp`，所以本分支当前没有温度采样任务。LVGL 任务、RGB 面板中断和主循环在 core 0。传感采集已经与 UI 分核，不能把 22 fps 解释为“另一核完全闲着”。
3. **“22 fps”不能直接归因于没用双核**。对照旧候选版与上游代码，有三处更直接的开销；本分支已分别落地 P1/P2/P3，但净收益仍待上板 A/B 确认：
   - LVGL 刷新周期默认 33 ms，性能监视器的上限本身只有约 30 fps；
   - 编译器是 DEBUG 优化级别，界面刷新又每 20 ms 全量写一遍 label/样式，产生大量无效重绘；
   - IMU 默认以 50 Hz 打逐样本串口日志，UART 输出很慢，会阻塞或打断同优先级/低优先级任务。
4. **本轮不把 LVGL 搬到 core 1**。LVGL 9.2.2 当前按单线程配置（`LV_OS_NONE`，软件绘制单元 1 个），RGB 屏的 flush 还在 LVGL 任务里**同步等换帧信号量**，而且面板事件回调与任务同核有握手约束；直接跨核迁移风险大于收益。本轮先做低风险、可回滚的三项优化并加只读探针，用上板数据决定是否值得做下一轮渲染拆核。

## 2. 技术栈验证：为什么 UI 现在跑在 core 0

### 2.1 任务分布

| 工作 | 所在核 / 优先级 | 源码依据 |
| --- | --- | --- |
| `app_main` → `hb_ui_start` 主循环、LVGL 任务 | core 0；LVGL 优先级由 4 提到 5，栈 8192 | `main/app_main.cpp`、`main/ui_port.cpp` 中 `task_affinity = xPortGetCoreID()` 与 `port_cfg.task_priority = 5` |
| IMU 采样 | core 1，优先级 1，栈 8192 | `main/imu_sample.cpp` 的 `xTaskCreatePinnedToCore(..., 1, nullptr, 1)` |
| （历史）温度采样 | 旧 main 为 core 1，优先级 2 | `main/temp_sample.cpp`（旧 main 原工程）；新 main 已移除 |
| RGB 面板中断/换帧回调 | 注册在调用 `bringup_display()` 的 core 0 | `main/ui_port.cpp` 的 `on_bounce_frame_done` 与 `esp_lcd_rgb_panel_register_event_callbacks` |

注：温度一行为旧 `main@7a4b31f` 的历史布局；上游 `main@5c137fb` 已无 `main/temp_sample.cpp`，本分支也不再创建温度采样任务。上表其余内容描述本分支实际代码。

### 2.2 LVGL 与 esp_lvgl_port 的实际行为【源码】

- 依赖版本：`lvgl/lvgl` 9.2.2、`espressif/esp_lvgl_port` 2.7.2；生成的配置为 `CONFIG_LV_OS_NONE=y`、`CONFIG_LV_USE_OS=0`、`CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=1`，没有开启 LVGL 多线程渲染或 Sysmon 之外的 SMP 支持。
- esp_lvgl_port 的 `lvgl_port_init` 只创建一个 `taskLVGL`，用递归锁 `lvgl_port_lock/unlock` 保护所有 LVGL 调用；`task_affinity = xPortGetCoreID()` 表示“创建任务时执行流所在的核”，不是自动选最闲核。
- 本工程主循环每约 20 ms 调一次 `bridge.tick(...)`，在锁内更新 `UiService::setModel/tick`，把数据变化写进控件；真正的 `lv_timer_handler()` 由 esp_lvgl_port 的 `taskLVGL` 按刷新周期执行。
- `configLV_DEF_REFR_PERIOD` 决定 LVGL 刷新定时器周期：默认 33 ms → 理论节拍上限约 30.3 fps；改成 16 ms 后上限约 62.5 fps。但主循环每 20 ms 才送一次新数据，连续变化画面的实际提交上限仍约 50 次/秒，因此 16 ms 不是“保证 60 fps”的承诺。
- LVGL 内置性能浮层（`CONFIG_LV_USE_PERF_MONITOR=y`）会周期性改自己的 label，本身也带来少量重绘；它报告的 FPS 是按内部节板估算并被 `1000 / LV_DEF_REFR_PERIOD` 限顶，不能代替真实 flush 计数。

### 2.3 RGB 同步 flush 的约束【源码】

`main/ui_port.cpp` 的 `lvgl_flush_cb` 当前流程：调用 `esp_lcd_panel_draw_bitmap()` 提交整屏（双缓冲、全屏 800×480 RGB565，两个帧缓冲都在 PSRAM）→ 清掉二元信号量旧通知 → 以 100 ms 超时等待 `on_bounce_frame_finish` 回调给出新通知 → 超时则告警并 `esp_lcd_rgb_panel_restart()` → `lv_display_flush_ready()`。

这把“渲染下一帧”和“等待屏幕读完上一帧”串在同一个任务上。源码注释还明确记录：任务亲和性必须与面板中断同核，否则可能丢掉帧切换通知，出现周期性超时与画面抽动。因此：

- 简单把 `task_affinity` 改为 1 属于高风险改动，本轮明确**不改**；
- 若上板数据证明 flush 等待占比高，正确方向是异步/队列化提交或优化缓冲策略（需要单独的架构设计和压力测试），而不是多加一把锁让两个核同时碰 LVGL 对象。

**对齐新 `main` 时核对到的上游状态【源码 / 构建实测】**：`origin/main@5c137fb` 的 `main/ui_port.cpp` 仍按旧签名调用四参数 `UiBridge` 与无参 `AppController::tick()`，与该提交里已更新的 `app/` 头文件并不匹配，裸 `main` 不能直接编译通过；同仓库 `docs/display-issue.md` 对“是否恢复握手”的描述也与这份 `ui_port.cpp` 的方案 A 代码不一致。本分支冲突处理时保留了在 `feature/ui-screens` 上验证过的握手 flush 版本，并按新 `AppController` / `UiBridge` / `HapticService` 接线；没有改动团队 `main`。适配细节见第 8.6 节。

## 3. 本轮迭代方案（按顺序实施）

| 阶段 | 改动 | 目的 | 风险/回退 |
| --- | --- | --- | --- |
| P0 观测 | `main/ui_port.cpp` 加只读性能探针；`hb_ui_start` 每 2 s 打一条汇总日志 | 先知道时间花在渲染、等待换帧还是喂数据 | 只增加时间戳读取与日志，不改握手、缓冲、面板参数；日志本身有开销，A/B 必须同口径 |
| P1 减少无效写 | `components/hb_ui/src/widgets.cpp`：`setText / setColor / setVisible / setArcPercent / setBatteryPercent` 先判等再调 LVGL；`components/hb_app/src/screens/watch_face.cpp(.h)`：表盘按原始值 epoch/steps/心率/体温比较后再格式化写控件 | 消除传感器没变时的重复 `lv_label_set_text`、样式写入与整对象重绘 | 换肤会重建控件，已在 `onCreate` 清零缓存；仅当值或“是否显示”变化才写 |
| P2 让采样与 UI 互拖 | `main/imu_sample.cpp`：任务固定到 core 1 优先级 1；`main/Kconfig.projbuild` 新开关 `CONFIG_HB_IMU_TRACE_SAMPLES` 默认关闭逐样本 CSV 日志 | 避免 50 Hz 原始样本串口输出拖慢 UI / 挤占总线与 CPU；上游新 `main` 已无温度任务，不再有温度优先级 2 抢占采样任务的问题 | 需要原始波形调试时在 menuconfig 打开该项重新编译；计步、校准、错误日志保持 |
| P3 释放软件开销与节拍 | `sdkconfig.defaults`：`CONFIG_COMPILER_OPTIMIZATION_PERF=y`（关闭 DEBUG/SIZE），`CONFIG_LV_DEF_REFR_PERIOD=33→16`；`main/ui_port.cpp` LVGL 任务优先级 4→5 | 让编译产物真正优化；放开刷新上限并小幅提高 UI 调度优先 | 改的是默认配置，已生成的旧 `sdkconfig` 要重新 `idf.py set-target esp32s3`（会重建 sdkconfig）或 menuconfig 核对；回退只需还原对应行/文件重新编译。性能模式增大代码体积，当前分区仍有 72% 余量 |
| P4 上板 A/B（待做） | 烧录后按第 5 节采集日志，填对比表 | 用数据验收 ≥30 fps 同负载、10 分钟 0 超时 | 若退化或超时增加，按第 6 节回退 |

> 说明：`CONFIG_LV_USE_PERF_MONITOR=y` 暂时保留用于和旧固件同屏对照；它本身有重绘成本，等上板确认收益基线、截图/数据留存后再评估关闭并复测。

## 4. 本机验证记录

### 4.1 仿真工程（MSVC + LVGL 9.2.2，不代表真机帧率）

- 配置：`cmake -S sim -B sim/build/perf -G "Visual Studio 17 2022" -A x64 -DLVGL_ROOT=<lvgl-9.2.2>`；构建目标 `ui_sim_tests` Release（`sim/build/` 与 `sim/out/` 均为本机忽略目录）。
- **2026-12-19 对齐新 `main@5c137fb` 并完成接口适配后【实测】**：用 `sim/build` 重新编译 `ui_sim_tests` 与 `ui_sim`（退出码 0；MSVC 链接器有 LNK4217 符号导入提示），执行 `SIM_OUT_DIR=sim/out/live-rebase ui_sim_tests.exe` 得 **`117 checks, 0 failed`，`ALL UI SIM TESTS PASSED (13 cases, 0 failed)`**。场景包含开机表盘、提醒弹窗与自动关闭、设置与亮度、换肤（midnight / morandi / cyber / forest / sand 五套）、字体字形扫描（缺字 0）、事件风暴与时钟推进等；截图在 `sim/out/live-rebase/`。
- **历史对照（旧 `main@7a4b31f` 上的性能候选版）**：基线（未改控件/表盘）与优化后分别运行完整场景，两轮均为 **`80 checks, 0 failed`，`ALL UI SIM TESTS PASSED (12 cases, 0 failed)`**。该 80/12 不是新 `main` 的回归数字。
- 基线截图存于 `sim/out/perf-baseline/`，优化后截图存于 `sim/out/perf-optimized/`（各 22 张）。PNG 文件哈希全部不同，但解码到 RGB 像素后发现差异只出现在**依赖真实墙上时钟的文字**上：普通页面只有左上状态栏时间变化（62 个像素，原始包围盒 `(62,17)-(70,29)`），表盘类页面还有大号时钟变化（1579 个像素，包围盒 `(62,17)-(272,180)`）。用 `sim/tools/compare_screenshots.ps1` 屏蔽时钟区域后，22 张图在遮罩外全部为 0 像素差异。PSNR/帧率并非此比较目标，目的是证明 P1 判等没有改变数据相同情况下的界面输出。

  ```powershell
  powershell -NoProfile -ExecutionPolicy Bypass -File sim/tools/compare_screenshots.ps1 `
    -BaselineDir sim/out/perf-baseline -CandidateDir sim/out/perf-optimized `
    -Mask '20,10,110,36;40,80,380,200'
  # 期望末行 total=22 identical=22；原始像素 bbox 与对比明细见 sim-pixel-compare*.log
  ```

### 4.2 固件构建（ESP-IDF 5.4.4，目标 esp32s3）

- **2026-12-19 新 `main` rebase 并适配后【实测】**：在工程副本备份旧 `sdkconfig`、用 `sdkconfig.defaults` 重新生成配置，再以 ESP-IDF v5.4.4 venv 执行 `idf.py build`，退出码 0。`task.bin` 大小 `0x11b450` 字节（1,160,272 B），应用分区 `0x400000` 字节，剩余 72%。SHA-256 等完整记录见第 8.6 节；嵌入式 app version 为 `a52ad4f`（构建时 HEAD，不随后续文档提交变化）。
- 代码侧无新增警告；唯一剩余提示是 `main/ui_port.cpp` 中 IDF 的 `on_bounce_frame_finish` 联合体成员已弃用（`-Wdeprecated-declarations`），不影响链接和产物。
- 本次生成配置已核对：`CONFIG_IDF_TARGET="esp32s3"`、`CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=240`、`CONFIG_COMPILER_OPTIMIZATION_PERF=y`、`CONFIG_LV_DEF_REFR_PERIOD=16`、`CONFIG_FREERTOS_HZ=1000`、`CONFIG_LV_OS_NONE=y`、`CONFIG_LV_USE_OS=0`、`CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=1`，未开启 `CONFIG_FREERTOS_UNICORE`。
- 构建在本机把 `dependencies.lock` 里的 idf 记录从 5.3.5 更新为 5.4.4；这是本机构建副产物，提交前恢复原锁定记录，不把升级 IDF 混入本次性能改动。
- 早先旧 `main` 上的构建数字（如 `0x11add0` / `1,158,608 B` 与第 8.5 节的 `0x11af30`）只保留为历史。新主线 rebase 后尚未烧录，故不把旧固件的任何帧率或 150 s 观察当作本固件的稳定性结论；上板 A/B 见第 5 节，历史真机记录见第 8 节。

## 5. 上板 A/B 怎么做（队友可直接照做）

1. 用本分支重新编译并烧录（先确认串口）：
   ```powershell
   idf.py -p COMx flash monitor
   ```
   若本地已有旧 `sdkconfig`，先删掉它或执行 `idf.py set-target esp32s3`，确保 `CONFIG_LV_DEF_REFR_PERIOD=16` 和 `CONFIG_COMPILER_OPTIMIZATION_PERF=y` 真正生效。
2. 开机日志先核对：应看到 `LVGL 任务配置: core 0 / 优先级 5 / 栈 8192`、`START 50Hz (连续采样 + 板载计步) core=1 prio=1`、`原始样本日志: 关`。
3. 在同一块板、同一供电和背光亮度下，分别跑旧固件（`7a4b31f` 或 `feature/ui-screens`）与本分支。每轮至少记录三个 2 s 窗口并取 30–60 s 稳态平均：
   - 表盘静止（仅时钟/心率/体温更新）；
   - 连续走动或晃动产生步数变化；
   - 连续切页/弹窗出现与消失。
4. 从每行 `性能(2s): ...` 抄录：
   - `提交 N 帧`：2 s 内真正交给面板的帧数，`N/2` 即提交帧率（主指标）；
   - `帧间隔均值/最大`：上一次 flush 入口到下一次入口，反映 UI 任务实际出帧节奏；
   - `flush 等待均值/最大`：提交后等待换帧回调的时间；它大说明受屏幕换帧/等待约束；
   - `主循环均值/最大`：`hb_ui_start` 的 20 ms 循环真实周期；远大于 20 ms 说明喂数据或锁竞争/阻塞；
   - `超时累计`：必须为 0；任何增长先当作正确性/时序问题排查，不当作普通掉帧；
   - 若屏上性能浮层仍开，记录其 FPS/CPU 作参考但不当唯一证据。
5. 建议记录表：

   | 场景 | 固件 | 提交帧/s | 帧间隔均值 ms | flush 等待均值 ms | 主循环均值 ms | 超时累计 | 备注（日志级别/主题/亮度） |
   | --- | --- | --- | --- | --- | --- | --- | --- |
   | 表盘静止 | 基线 |  |  |  |  |  |  |
   | 表盘静止 | 本分支 |  |  |  |  |  |  |
   | 走动计步 | 基线 |  |  |  |  |  |  |
   | 走动计步 | 本分支 |  |  |  |  |  |  |
   | 连续交互 | 基线 |  |  |  |  |  |  |
   | 连续交互 | 本分支 |  |  |  |  |  |  |

6. 验收：相同负载下提交帧率稳态平均 ≥30 fps，连续 10 分钟 `超时累计=0`，且仿真回归全部通过。达到后保留固化配置；若只在静止达标，记录真实场景数字，不把局部结果写成全面达标。

## 6. 回退与后续判断

- 任一阶段异常：`git revert <本次提交>` 后重新 `idf.py build flash`；探针日志本身可独立保留做观测。也可仅还原 `sdkconfig.defaults` 的优化/刷新周期重新编译对照。硬件相关 P2 若怀疑任务迁移，临时删去 `xTaskCreatePinnedToCore` 的 core 参数恢复内核自选（保留默认关日志）。
- 拿到 P0 数据后的下一步决策树：
  - **主循环均值明显 >20 ms，flush 等待不大**：优先查锁竞争/渲染耗时/PSRAM cache miss；把更新改为事件驱动或降低喂数据频率，必要时把单页刷新粒度做细，而不是先拆核。
  - **帧间隔稳定在约 33 ms 或 20 ms**：说明被 LVGL 周期或喂数周期限制；先评估是否需要把 `tick` 周期进一步降到 10 ms 或让 LVGL 16 ms 定时器真正驱动连续帧，代价是功耗与总线带宽上升。
  - **flush 等待占大头**：方向是异步 flush、三缓冲/局部刷新或减少整屏提交，需再查 PSRAM 带宽、面板时序及 esp_lcd 回调；不要只盯着 CPU 主频。
  - **core 1 确实大量空闲且 UI 核过载**：再立单独 SMP 方案——保留面板中断与任务同核约束，评估把纯计算渲染放到另一核、用队列提交脏区给显示任务；要全量压力测试、回滚开关和实测，不直接改 `task_affinity`。
- 关闭或保留 `CONFIG_LV_USE_PERF_MONITOR`：它用于对照旧固件；若最终决定关闭，需在关闭后再测一次提交帧率并同步更新本文数据，因为负载已变化。

## 7. 实测摘要（本机，截至本分支本机验证）

| 项目 | 结果 | 等级 |
| --- | --- | --- |
| 编译（ESP-IDF 5.4.4，esp32s3，rebase 并适配新 main 后） | 成功，`task.bin` 0x11b450 字节（1,160,272 B），分区余 72%，SHA-256 `d95f9265…` | 实测 |
| 主机回归（rebased 树） | `task_tests` 16 场景 / 0 失败；`ui_logic_tests` 18 场景 / 0 失败 | 实测 |
| 仿真回归（适配新 main 后） | 13 场景 / 117 检查，0 失败；界面中文字形缺失 0 | 实测 |
| 旧 main 性能候选版基线 vs 优化后仿真截图 | 22 张全部：遮罩外 0 像素差异（原始差异仅为墙上时钟文字）；仅历史版本 | 实测 |
| 新 main rebase 后的真机帧率/超时/温升 | 未烧录，未验证；需按第 5 节板上采集 | 待上板 |

## 8. 真机记录与 I2C 鲁棒性整合（2026-12-19）

### 8.1 取证方式

- 固件：`7ea2626`（本轮优化完成时，尚未整合 I2C 修复），ESP-IDF v5.4.4，app version 为 `2bcd2d4-dirty`，编译时间 Dec 19 2026 10:02:28。
- 板上芯片 ESP32-S3 rev0.2、240 MHz、8 MB PSRAM；RGB 屏 800×480、驱动 ID `0x4384`；运动传感器 `WHO_AM_I=0x74`（MPU6500 兼容），TMP117 使用 GPIO19/20 软件 I2C；GT9xxx 触摸在 `0x14`，MPU 在 `0x68`。
- 经 CH340 对应 COM4，波特率 115200，采集脚本 `tools/serial_capture.py`。原始字节保存在 `serial-optimized-ch340-run1.bin`、`serial-optimized-ch340-run2-long.bin`；`run1.clean.txt` 是去掉 ANSI 颜色控制符后的可读稿。这里的 uptime 均为固件日志时间。

### 8.2 启动阶段与静止阶段要分开看【实测 + 源码】

启动日志确认优化配置生效：`LVGL 任务配置: core 0 / 优先级 5 / 栈 8192`、`imu: START 50Hz (连续采样 + 板载计步) core=1 prio=1`、`原始样本日志: 关`；RGB565 双缓冲位于 PSRAM。

| 口径 | 结果 | 说明 |
| --- | --- | --- |
| 首次带复位抓取 | 12:57:27–12:58:43，38126 字节；uptime 约 3.6–74.2 s，共 36 条周期统计 | 采集启动阶段完整 |
| 启动阶段 | 探针首条统计（uptime 3.636 s，界面 3.541 s 启动）已计到 9 次提交；该窗口仅约 95 ms，不能除以 2 s 当作稳态帧率 | 大量控件刚创建、渲染突发 |
| 人工观测 | 用户报告刚开机时性能浮层约 **40～43 fps** | 属人工观测，助手未独立复现这一数字；与启动突发的方向一致，但不等于持续负载验收 |
| 静止阶段 | 每 2 s 提交 6～9 帧（后续完整窗口通常 6～8 帧），稳态约 **3.4 帧/s**；两次提交间隔均值约 296～300 ms | 同一轮采集的 36 条统计 |
| flush 等待 | 均值约 9.3 ms，累计最大 26.3 ms；刷新超时累计始终为 0 | 相对 300 ms 周期占比不大 |
| 主循环 | 完整窗口平均约 25～28 ms，累计最大 108.5 ms（首窗未形成完整统计） | 主循环按 20 ms 延时但实际均被拖长约 5～8 ms |

**为什么静止只有约 3.4 帧/s：**LVGL 内置性能浮层每 300 ms 重写一次自己的标签，触发局部重绘；`UiService` 的表盘在数值不变且未到 1 s 刷新点时不再写控件，所以稳定状态下每次刷新基本都由性能浮层自己的 300 ms 自刷新驱动。该数字说明的是“静止界面 + 性能浮层”的提交节拍，**不是渲染通路的能力上限，也不能拿来证明优化退化**。要验收持续 ≥30 fps，必须在同一可控重绘负载下比较基线与优化版，而不是只看静止表盘或开机瞬间。

### 8.3 长时运行复现看门狗【实测】

第二段抓取不带复位，日志时间 13:00:56–13:04:07，24105 字节，覆盖 uptime 209.75–398.15 s（约 188 s），共 46 条周期统计。期间提交总计 315 帧，平均约 3.42 帧/s；flush 等待均值约 9.53 ms、累计最大 26.3 ms，主循环完整窗口均值约 26.0 ms、累计最大 95.0 ms，超时累计仍为 0。

- **uptime 约 302 s**：IMU 持续占用 CPU1，IDLE1 从此得不到运行；
- **uptime 310.081 s**：首次触发 TWDT，打印 `IDLE1 (CPU 1)` 未喂看门狗、`Tasks currently running: CPU 0: IDLE0 / CPU 1: imu_sample`；
- 之后到 398.081 s，每约 8 s 重复一次，共 12 次；
- 同时 CPU0 的 UI 探针仍每 2 s 输出、温度任务仍每约 5 s 输出。因此不是整机掉电，也不是 LVGL 与 IMU 互锁，而是 IMU 任务卡住并饿死同核 IDLE。

用 `xtensa-esp-elf-addr2line` 对 `build/task.elf` 符号化，告警堆栈为：

```text
sampleTask                   main/imu_sample.cpp:78
Mpu6050::read                components/hb_driver/src/mpu6050.cpp:93
Mpu6050::readRaw             components/hb_driver/src/mpu6050.cpp:78
hb::I2CBus::read             components/hb_hal/src/i2c_bus.cpp:96
i2c_master_transmit_receive  ESP-IDF i2c_master.c:1260
s_i2c_send_commands          ESP-IDF i2c_master.c:544（NACK 后 while (i2c_ll_is_bus_busy)）
```

直接可见的阻塞点是 IDF v5.4.4 的 I2C 主机驱动在 NACK 收尾路径忙等 `bus_busy`，这条等待不受我们传给事务的 50 ms 超时保护。设备处于一条与触摸共用的硬件 I2C 总线上，TMP117 走独立的软件 I2C，所以温度仍能更新。

### 8.4 整合的修复与验证边界

`origin/fix/i2c-bus-robustness`（`edc431919879c197aafb68a636e2c50d70769290`，基于 main）只改 3 个文件、+76/-6 行：

1. `components/hb_bsp/TOUCH/gt9xxx.c`：触摸读写超时由 `-1`（永久等待）改为 100 ms；新增偶发/持续失败日志；记录失败次数。
2. GT9xxx 和 `hb::I2CBus` 的设备配置增加 `scl_wait_us=20000`，与 IDF probe 的 20 ms 对齐，避免把从机正常 SCL 拉伸误判为超时。
3. `I2CBus` 增加只增不减的 `Stats{reads,writes,fails,lastErr}`，失败日志带 `esp_err_to_name`；读写在成功时累计计数，重试耗尽时记录最后错误码。

上游提交说明的记录：修复前在 ESP-IDF 5.3.5 实板 120 s 内出现 8 次 I2C 事务超时、启动时 MPU 读取失败；修复后 150 s 内 0 超时、0 失败、无 WDT。提交把根因描述为触摸以 `-1` 无限等待并握着 IDF 总线锁，拖死共用总线的 MPU。

**整合情况（rebase 前的中间记录）：**最初在旧的合成基线上把该提交重放于 `7ea2626` 之上，得到 `1178f7b`；无代码冲突。当时用 ESP-IDF v5.4.4 重新构建成功（1679 步，退出码 0），`task.bin` 为 `0x11af30` 字节，SHA-256 前缀 `78d439b1485bbe10`。该结果仅作历史记录；最终对齐真实 `main` 后的提交与产物见 8.5 节。

**仍未验证：**板子已离线，整合后的固件尚未烧录、未做上板回归。上游的 150 s 无告警观察短于我们在 v5.4.4 上首次复现的约 302 s，因此不能据此宣布该问题在本分支已彻底关闭。板子恢复后应先烧录 8.6 节列出的最新 rebase 后产物，连续抓取至少 10 分钟（覆盖并超过旧版首次故障时刻），核对无 `task_wdt`、无 `i2c` 失败、无 `性能超时`，再做第 5 节的持续重绘 A/B。

### 8.5 rebase 到旧 main@7a4b31f 与重新验证（2026-12-19，历史记录，已被 8.6 取代）

- **取回真实上游对象：**在 Git 的 schannel 凭据不可用的环境里，用 dulwich + urllib3 匿名 fetch `origin`。确认 `refs/remotes/origin/main` 为 `7a4b31f30839b8ba3adb4637226c6f0d1477eb99`，`refs/remotes/origin/fix/i2c-bus-robustness` 为 `edc431919879c197aafb68a636e2c50d70769290`（其父正是真实 `main`）。
- **统一用 rebase：**先把本地 `main` 对齐到 `origin/main@7a4b31f`；把 `perf/ui-framerate` 重放到真实 `main` 上，并剔除旧沙箱历史中仅用于替代上游的合成基线提交。最终 `git log origin/main..HEAD` 只有三个提交：`c64fce6`（`perf(ui): instrument frame pipeline and cut redundant refresh work`）→ `f7984ac`（`fix(i2c): 触摸改用有界超时 + SCL 拉伸等待对齐 20ms，总线故障可观测`）→ `8d07788`（`docs(perf): record hardware captures and I2C fix integration`），随后是本节的文档记录提交。无合并提交、无冲突残留。
- **提交映射：**`7ea2626 → c64fce6`（性能）；本地重放件 `1178f7b → f7984ac`（I2C，内容仍是上游 `edc4319` 的 3 文件 +76/-6）；`e86704f → 8d07788`（记录）。rebase 前后树只差上游 `main` 已修正的两个文档文件名（`firmware/health-band/docs/01_关键函数说明.md`、`02_界面操作说明.md`），代码树一致。旧分支头保存为本地备份 `backup/perf-ui-framerate-pre-rebase`（`e86704f`），不进入主线历史。
- **清理后全量构建【实测】：**在 `perf/ui-framerate@8d07788` 上先 `idf.py fullclean`（退出码 0），再用 ESP-IDF v5.4.4、目标 `esp32s3` 执行完整构建，共 1679 步、退出码 0（`IDF_EXIT=0`）。`dependencies.lock` 仅被本机 IDF 临时改写版本号，不进入提交。
- **rebase 后产物：**`build/task.bin` 为 1,158,960 字节（`0x11af30`），SHA-256 `174545b1a0298b799f5d88d1178d7de480da9c77ddde341d38479dab56fe1e80`；bootloader SHA-256 `20e830564f34d44fc73247d9365612f7d5b155326caaa82dc5d5c060490df251`；partition-table SHA-256 `891f9f8f2887425304c605a76bbf618cc1a88df6ce72771c75a098066f05f219`。产物保存在工作区 `firmware/rebase-8d07788/`（被 `.gitignore` 忽略，不入库）；嵌入式 app version 为 `8d07788`。
- **边界不变：**以上为编译验证，不是上板验证；rebase 后固件尚未烧录。板子离线，因此 I2C 长时间稳定性与受控重绘下的 ≥30 fps 仍需按第 5、8.4 节上板确认。

| 项目 | 当前结论 | 证据等级 |
| --- | --- | --- |
| 双核/性能编译/任务亲和/日志开关 | 启动日志逐项确认生效 | 实测 |
| 启动阶段约 40～43 fps | 用户人工观测；探针见到启动突发，未做受控复现 | 人工观测 + 实测迹象 |
| 静止界面约 3.4 帧/s | 两次抓取共 82 条统计；由性能浮层 300 ms 自刷新主导 | 实测 + 源码 |
| 旧候选版 `7ea2626`（rebase 后 `c64fce6`）长时运行 | 约 302 s 起 IDLE1 被饿死，310 s 首报 WDT | 实测，问题未解决于该提交 |
| rebase 后 `f7984ac`（含 I2C 修复） | `idf.py fullclean` 后 ESP-IDF 5.4.4 全量编译通过；未上板回归，不宣称已稳定 | 构建实测；稳定性待验证 |
| 持续负载 ≥30 fps | 尚无同负载基线/优化对照数据 | 待做 |

### 8.6 对齐重写后的 main@5c137fb、接口适配与复验（2026-12-19，当前有效）

- **远端主线已历史重写【实测】**：旧对齐结果推送到远端后核对 GitHub API，发现 `main` 已推进/重写为 `5c137fb67205a7735516b1d1a285f33ba3c82cc6`（`jumping egg with no jitter`），线性经过 `4e1ed61 → 4b706aa → fc632cd → 104083a → 4fac1a9`；旧 `7a4b31f` 链不再是其祖先，旧基线上的远端 `perf/ui-framerate@5bcd093` 因此不能直接快进合并。主线更新同时重构了 `hb_app`、`app_main.cpp`、`imu_sample.cpp` 等，移除旧温度任务，新增触感服务与运行模式等。
- **只重放自己的提交【实测】**：本地保留备份 `backup/perf-ui-framerate-pre-rebase`（`e86704f`）与 `backup/perf-ui-framerate-rebuilt-on-7a4b31f`（`5bcd093`）。直接 `git rebase origin/main` 会把旧基线相对更早祖先的提交也纳入重放并产生大范围冲突；中止后改用 `git rebase --onto origin/main 7a4b31f perf/ui-framerate`，先得到 `5c137fb → 010b7ca → 114b7b6 → ebb716f → a52ad4f` 这四个原本分支提交；其上再提交本轮装配适配与文档，最终相对 `origin/main` 共五个线性提交、无合并提交。`origin/main` 本身未改动。
- **冲突取舍与适配【源码 / 编译实测】**：对上游已重构的装配层，保留上游新的数据结构、服务拆分与界面改动；本分支保留帧探针、控件判等/表盘缓存、IMU 分核与日志开关、I2C 有界超时修复，以及 `feature/ui-screens` 上验证过的握手 flush。由于新 `AppController` / `UiBridge` 构造函数和 `tick` 签名已变化（见 `app/controller.h`、`app/ui_bridge.h`），且裸 `origin/main` 的 `main/ui_port.cpp` 与这些新头文件不一致，本分支在 `main/ui_port.cpp` 完成装配：
  - 定义 `BoardHapticOutput : hb::HapticOutput`，把 `pulse(percent,durationMs)` / `stop()` 转到 `hb_bsp_motor_pulse` / `hb_bsp_motor_stop`，装配前调用 `hb_bsp_motor_init()`；
  - 以 `AppController app(bus, &motor)` 和 `UiBridge bridge(bus, app.stepService(), app.sedentaryService(), app.settings(), app.haptics(), app.stateMutex())` 构造；订阅 `Alert` / `AlertCleared` 并转交 `bridge.onEvent`；
  - `localHourUtc8()` 从系统时间计算本地小时；RTC 早于 2000-01-01 时返回 `-1`（不把未对时的 1970 误作零点），否则交给免打扰时段判断；
  - 主循环每约 20 ms 调用 `app.tick(loop_now_us, hb_imu_steps(), localHourUtc8())` 与 `bridge.tick(now_ms, steps)`，保留探针与握手 flush。旧的独立温度采样任务已由上游移除，本分支没有新增温度采样任务。
- **构建【实测】**：用 ESP-IDF v5.4.4、目标 `esp32s3` 重新生成 `sdkconfig` 并完整构建，最终退出码 0；仅剩 IDF `on_bounce_frame_finish` 成员弃用的提示。`task.bin` 为 1,160,272 字节（`0x11b450`，分区余 72%），SHA-256 `d95f926560b400b188f03ccf52f31ceac1fa0827eaa949de4af81fc2444eaf77`；`bootloader.bin` 20,928 字节，SHA-256 `9a499010865997491bff3ae83376eaa333188b5b7301ae892672f84eff4eeb14`；`partition-table.bin` 3,072 字节，SHA-256 `891f9f8f2887425304c605a76bbf618cc1a88df6ce72771c75a098066f05f219`。副本在 `firmware/rebase-a52ad4f/`（工作区忽略目录，不入库）；嵌入式 app version 是 `a52ad4f`，即构建时提交，不随后续文档提交改变。
- **回归【实测】**：`tests/host` 的 `task_tests` 为 `16 cases, 0 failed`，`ui_logic_tests` 为 `18 cases, 0 failed`，退出码均 0；仿真 Release 重新构建并执行 `ui_sim_tests` 为 `117 checks, 0 failed`、`13 cases, 0 failed`，缺字扫描 0。
- **边界与下一步【待上板】**：这一轮只完成源码对齐、装配适配、编译、主机与仿真回归。没有把新 rebased 固件烧到板上，真机持续帧率、10 分钟无超时/WDT、触感与免打扰联动仍须按第 5、8.4 节实测后再写入结论。用于上板的是 `firmware/rebase-a52ad4f/task.bin` 同次构建产物或重新构建同提交；旧线 22 fps 观测、A/B 与恢复后的 I2C 长稳数据均不自动继承。
