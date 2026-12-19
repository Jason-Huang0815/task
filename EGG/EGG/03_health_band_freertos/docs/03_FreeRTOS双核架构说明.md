# FreeRTOS 双核架构说明

> 工程：`03_health_band_freertos`（ESP32-S3 智能健康手环 · FreeRTOS 双核版）
> 平台：ESP32-S3（Xtensa LX7 双核 @240 MHz）+ ESP-IDF v5.3.5（FreeRTOS 10.x，SMP 双核）+ LVGL 8.4.0
> 目标：在 02_health_band_ui 的界面基础上，把"单任务轮询"改造成**按核分工的多任务系统**，
> 并演示队列、事件组、任务通知、软件定时器、互斥锁五类 FreeRTOS 机制的**正确用法**。

---

## 1. 为什么要双核

02 工程的结构是：

```
app_main → lvgl_demo() → while(1) { lv_timer_handler(); vTaskDelay(10); }
                            ├─ 200 ms 刷新界面（800×480 全屏重绘）
                            └─ 1 s  生成测试数据
```

所有事情挤在一个任务里，一旦接上真实传感器（100 Hz 采样 + 滤波 + 峰值检测），就会出现：

| 问题 | 现象 |
| --- | --- |
| 采样节拍被刷屏打断 | `lv_timer_handler()` 一次全屏刷新要几毫秒到十几毫秒，采样周期抖动 |
| 采样阻塞界面 | 等 IIC 读数（几百 µs~ms）时界面掉帧，滑动卡顿 |
| 无法定优先级 | 谁都不能抢谁，实时性无从谈起 |

ESP32-S3 有两个核，正确的做法是**让界面独占一个核**，另一个核专门做采集/算法/通信：

```
        Core 0 (PRO_CPU)                          Core 1 (APP_CPU)
┌──────────────────────────────┐        ┌──────────────────────────────┐
│                              │        │ sensor ──队列──► algo        │
│        ui (LVGL)             │  事件组 │ sys   comm   monitor         │
│  （独占整核，渲染不被抢占）    │ ─────► │ （实时性要求高，优先级可调）   │
│  ★ 与 RGB 屏 DMA/EOF 中断同核 │ ◄───── │                              │
└──────────────────────────────┘  命令队列 └──────────────────────────────┘
```

> **哪一核跑界面不是随便选的。** RGB 屏的 DMA/EOF 中断是在 `esp_lcd_new_rgb_panel()` 里创建的，
> 而这个调用发生在 `app_main`——也就是核 0。界面的 `flush_cb` 把像素直接写进那块 PSRAM 帧缓冲，
> 只有"写"和"读"在同一个核，才能同时满足 DCache 一致、LVGL 时基一致、帧缓冲切换有序这三条。
> 把界面放到核 1 会同时破坏这三条，表现为屏幕持续闪烁/撕裂（踩坑全过程见 8.1 节）。
> 所以**界面占核 0，采集/算法/系统服务/通信/监控全部搬去核 1**——依然是双核并行，
> 而且符合硬件亲和性，不是妥协。

实测效果：界面滑动/切页动画稳定，采样周期误差 < 1 ms，心率算法再重也不影响触摸响应。

---

## 2. 任务总表

任务定义集中在 `main/APP/rtos/app_rtos.c` 的 `s_tasks[]` 表里，**一处定义、统一创建**：

| 任务 | 核心 | 优先级 | 栈 | 驱动方式 | 职责 |
| --- | --- | --- | --- | --- | --- |
| `ui` | **0** | 6 | 12 KB | LVGL 定时 + 事件组 | 建界面、跑 `lv_timer_handler()`、处理触摸、响应久坐提醒。**必须与 RGB 屏中断同核** |
| `sensor` | 1 | 5 | 4 KB | `vTaskDelayUntil` 10 ms 周期 | 三路传感器采样：PPG 100 Hz / 加速度 50 Hz / 体温 1 Hz |
| `algo` | 1 | 6 | 4 KB | 阻塞在采样队列上 | 计步、心率、血氧、体温滤波，每 500 ms 发布一次 |
| `sys` | 1 | 4 | 4 KB | 命令队列（200 ms 超时） | 时钟走字、久坐状态机、测量倒计时、命令处理、定时同步 |
| `comm` | 1 | 3 | 4 KB | 任务通知（120 s 兜底） | 打包 13 字节报文 + CRC16，模拟 BLE 上传 |
| `monitor` | 1 | 2 | 4 KB | 10 s 周期 | 打印双核任务表、CPU 占用、栈水位、队列积压、内存 |

核编号由 `main/APP/rtos/app_ipc.h` 里两个宏统一决定，任务表只引用宏，不写死数字：

```c
#define APP_CORE_UI     0       /* PRO_CPU: LVGL 界面, 与 RGB 屏中断同核 */
#define APP_CORE_ACQ    1       /* APP_CPU: 采集/算法/系统服务/通信/监控 */
```

创建代码（`app_rtos.c`）：

```c
BaseType_t ret = xTaskCreatePinnedToCore(s_tasks[i].entry,   /* 入口 */
                                         s_tasks[i].name,    /* 名字，串口里能看到 */
                                         s_tasks[i].stack,   /* 栈，单位字节 */
                                         NULL,
                                         s_tasks[i].prio,    /* 优先级 */
                                         NULL,
                                         s_tasks[i].core);   /* ★ 绑定到哪个核 */
```

> `xTaskCreatePinnedToCore()` 的第 7 个参数就是核编号（0/1）。
> 用 `xTaskCreate()` 创建的任务是"不绑定"的，调度器可能把它放到任意核，
> 双核系统里**必须显式绑定**，否则界面任务可能跑到核 1 和算法抢 CPU，
> 更糟的是可能被调度到非 RGB 中断所在的核，直接踩 8.1 那个坑。

### 2.1 优先级怎么定

单核内按"实时性"排，不按"重要性"排：

```
algo(6) > sensor(5) > sys(4) > comm(3) > monitor(2) > IDLE(0)
```

- **algo 比 sensor 高一级**：采样点一入队，算法立刻抢占采集任务把数据处理掉，
  队列不会越积越多（监控里能看到 PPG 队列常年在 0~2 之间）；
- **sensor 次高**：采样节拍不能被低优先级任务拖慢，用 `vTaskDelayUntil` 保证周期精确；
- **sys 居中**：1 Hz 业务，晚几十毫秒无所谓；
- **comm 低**：同步是"有空再干"的活；
- **monitor 最低**：只在所有任务都阻塞时才跑，几乎不占 CPU；
- **ui 在另一个核**：与上面所有任务**没有优先级竞争关系**，这正是双核的价值。

> 优先级不要随意设成 10 以上：ESP-IDF 自己的 `ipc0/ipc1`（24）、`esp_timer`（22）、
> `Tmr Svc`（1）都在跑，业务任务压过它们会引起系统级问题。

---

## 3. 五类 IPC 机制与用途

`main/APP/rtos/app_ipc.c` 把所有内核对象集中创建，避免"到处 `xQueueCreate`"。

| 机制 | 本工程用在哪 | 为什么用它 |
| --- | --- | --- |
| **队列** `xQueueCreate` | ① 采样队列 sensor→algo<br>② 命令队列 ui→sys | 传"数据"，有缓冲，天然解决生产/消费速度差；消费者可以阻塞等待，不忙等 |
| **事件组** `xEventGroupSetBits/WaitBits` | 核 1 各任务 → 核 0 界面 | 传"状态位"，同类通知可合并（界面只需知道"有变化"），比队列省内存、不会因为界面来不及处理而丢最新状态 |
| **任务通知** `xTaskNotifyGive/ulTaskNotifyTake` | sys → comm | 一对一唤醒，不需要额外内核对象，比二值信号量更快更省 |
| **软件定时器** `xTimerCreate` | LED 1 s 心跳 | 周期性小事不用单独开任务，回调在 Timer Service 任务里跑 |
| **互斥锁** `xSemaphoreCreateRecursiveMutex` | 保护 `app_data` | 跨核共享数据的唯一正确做法：拷贝快照，而不是共享指针 |

### 3.1 数据流全景

```
                 ┌──────────── 核 1 ────────────────────────────────┐
sensor_sim ──► task_sensor ──[ppg/motion/temp 队列]──► task_algo ──► algo.c
                                                             │
                                                             ▼ app_data_set_*()
                                                     ┌───────────────┐
                                                     │  app_data     │◄── task_sys（时钟/久坐/测量）
                                                     │ 递归互斥锁     │◄── task_comm（同步状态）
                                                     └───────┬───────┘
                                                             │ app_evt_set(APP_EVT_DATA)
                                                             ▼
                                                     ┌───────────────┐
                                                     │  事件组 s_evt │
                                                     └───────┬───────┘
                 └───────────────────────────────────────────│──────┘
                                                             ▼
                 ┌──────────── 核 0 ────────────────────────────────┐
                 │  task_ui: app_evt_wait() → ui_app_on_sit_alert()  │
                 │           lv_timer_handler() → 200 ms 刷新页面     │
                 │           触摸按钮 → app_cmd_post() ──┐            │
                 └───────────────────────────────────────│──────────┘
                                                         ▼ 命令队列
                                                核 1 的 task_sys 处理
```

### 3.2 事件组：为什么不是队列

界面刷新是"**取最新状态**"型需求，不是"**逐条处理**"型需求：

- 用队列：核 1 每秒写 5 次数据 → 界面要消费 5 条消息，还得自己合并；
- 用事件组：5 次置位合成 1 个 bit，界面醒了刷新一次就够，**永远不会积压**。

```c
/* 核 1：写完数据顺手置位（app_data.c 里每个 set_* 都调） */
app_evt_set(APP_EVT_DATA);

/* 核 0：等事件，顺便用 LVGL 给的建议超时时间 */
uint32_t next_ms = lv_timer_handler();
EventBits_t bits = app_evt_wait(APP_EVT_ALL, pdMS_TO_TICKS(next_ms));
```

`xEventGroupWaitBits(..., xClearOnExit = pdTRUE, ...)` 的"取到就清位"语义，
正好对应"我已经看过最新状态了"。

### 3.3 任务通知：比信号量更轻的一对一唤醒

`comm` 任务平时完全不占 CPU：

```c
/* comm 任务：阻塞等通知，2 分钟兜底超时 */
ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(120000));

/* sys 任务：到同步时刻直接"点名"唤醒，不需要额外创建信号量 */
app_comm_notify();     /* 内部就是 xTaskNotifyGive(s_comm_task) */
```

任务通知直接写目标任务 TCB 里的通知值，省掉一个内核对象、也省一次调度判断，
是 FreeRTOS 里开销最小的同步方式（代价是只能一对一）。

### 3.4 互斥锁：跨核共享数据的唯一正确姿势

`app_data` 里所有读写都加锁，且用**递归锁**（允许同一任务嵌套加锁，
`app_data_set_sit()` 内部再调 `app_data_snapshot()` 也不会自锁）：

```c
void app_data_snapshot(app_data_t *out)
{
    app_data_lock();                       /* xSemaphoreTakeRecursive(portMAX_DELAY) */
    memcpy(out, &s_data, sizeof(app_data_t));   /* 拷一份完整快照 */
    app_data_unlock();
}
```

界面永远拿"快照"而不是指针，所以不会读到"步数已更新、热量还没更新"的中间状态。

> **不要**在两个核之间共享裸全局变量做通信。即使是一个 `uint32_t`，
> 编译器优化和 Xtensa 的非原子读改写都可能让你读到撕裂的值。

### 3.5 软件定时器：LED 心跳

```c
s_led_timer = xTimerCreate("led", pdMS_TO_TICKS(1000), pdTRUE, NULL, led_heartbeat_cb);
xTimerStart(s_led_timer, 0);
```

回调 `led_heartbeat_cb()` 运行在 FreeRTOS 的 Timer Service 任务里（不是中断），
所以里面可以放心调 `gpio_set_level()`。LED 1 s 翻转一次，肉眼就能确认"系统没死"。

---

## 4. 启动时序

```
上电
 │
 ├─ bootloader → 分区表 → 应用
 │
 ├─ app_main（核 0，8 KB 栈）
 │    ├─ nvs_flash_init()              设置项掉电保存
 │    ├─ lvgl_port_init()              lv_init / LCD / 触摸（★ RGB 屏中断在这里创建，落在核 0）
 │    │     └─ 此时还没有任何任务，不存在竞争
 │    ├─ app_rtos_start()
 │    │    ├─ app_ipc_init()           建 4 个队列 + 1 个事件组
 │    │    ├─ app_data_init()          建递归互斥锁 + 填初值
 │    │    ├─ led_init() + 软件定时器
 │    │    └─ xTaskCreatePinnedToCore × 6
 │    └─ vTaskDelete(NULL)             app_main 自己退出，让出 8 KB 栈
 │
 ├─ 核 0：ui 任务 ui_app_start() 建界面，然后进 lv_timer_handler 循环
 └─ 核 1：sensor / algo / sys / comm / monitor 开始跑
```

> 顺序要点：
> 1. **LVGL 的 `lv_init()` 必须在建界面对象之前**（在 `lvgl_port_init()` 里完成）；
> 2. **界面对象必须在 ui 任务里创建**（LVGL 非线程安全，所有 `lv_xxx()` 只能来自同一个任务）；
> 3. **IPC 对象必须在任务创建之前**，否则任务一启动就可能用到空句柄。

---

## 5. 关键代码逐段说明

### 5.1 采样任务：一拍三率（`task_sensor.c`）

```c
TickType_t last = xTaskGetTickCount();

for (;;) {
    sensor_sim_ppg(&ppg);                       /* 100 Hz：每拍都采 */
    app_sample_push_ppg(&ppg);

    if ((tick & 1u) == 0u) {                    /* 50 Hz：每 2 拍 */
        sensor_sim_motion(&motion);
        app_sample_push_motion(&motion);
    }

    if ((tick % 100u) == 0u) {                  /* 1 Hz：每 100 拍 */
        app_sample_push_temp(sensor_sim_temp_x10());
    }

    tick++;
    vTaskDelayUntil(&last, pdMS_TO_TICKS(10));  /* ★ 绝对时刻排程，周期不漂移 */
}
```

`vTaskDelayUntil` vs `vTaskDelay`：

| 写法 | 实际周期 |
| --- | --- |
| `vTaskDelay(10)` | 10 ms + 本次循环耗时 → 越跑越慢（漂移累积） |
| `vTaskDelayUntil(&last, 10)` | 严格 10 ms，处理耗时被自动补偿 |

队列满时 `app_sample_push_*` 返回 `pdFALSE`（内部 `xQueueSend(..., 0)`），
采集任务**不阻塞**，只记一次丢弃计数 —— 实时系统里"宁可丢一个采样点，也不能拖慢节拍"。

### 5.2 算法任务：消费者（`task_algo.c`）

```c
while ((n < 16) && (app_sample_pop_ppg(&ppg, 0) == pdTRUE)) {
    algo_feed_ppg(&ppg);                        /* 一次最多消化 16 个点 */
    n++;
}
while (app_sample_pop_motion(&motion, 0) == pdTRUE) algo_feed_motion(&motion);

if ((now - last_pub) >= pdMS_TO_TICKS(500)) {   /* 每 500 ms 汇总发布 */
    algo_publish();
    last_pub = now;
} else if (n == 0) {
    vTaskDelay(pdMS_TO_TICKS(10));              /* 没数据就让出 CPU */
}
```

`algo_publish()` 只写"变化过的字段"：数据层每次写入都会置事件位唤醒界面，
如果无脑全写，界面每秒会被唤醒几十次，白白烧 CPU。

### 5.3 系统服务任务：命令 + 周期二合一（`task_sys.c`）

```c
for (;;) {
    app_cmd_t cmd;

    if (app_cmd_fetch(&cmd, pdMS_TO_TICKS(200)) == pdTRUE) {   /* 兼作睡眠 */
        handle_cmd(&cmd);
    }

    if (++s_loop_cnt >= LOOPS_PER_SEC) {                        /* 5 × 200 ms = 1 s */
        s_loop_cnt = 0;
        tick_1s();
    }
}
```

一个 `xQueueReceive(..., 200ms)` 同时做到了"等命令"和"定时睡眠"两件事，
不需要额外的定时器，也不忙等。

### 5.4 界面任务（`task_ui.c`，绑核 0）

```c
ui_app_start();                                  /* 所有 LVGL 对象在这里创建 */

for (;;) {
    lvgl_port_tick_update();                     /* ★ 在界面核本地推进 LVGL 时基 */
    uint32_t next_ms = lv_timer_handler();       /* 返回"下次该处理的时间" */
    if (next_ms == 0) next_ms = 1;
    if (next_ms > 20) next_ms = 20;              /* 最多睡 20 ms，保证触摸响应 */

    EventBits_t bits = app_evt_wait(APP_EVT_ALL, pdMS_TO_TICKS(next_ms));

    if (bits & APP_EVT_SIT_ALERT) ui_app_on_sit_alert();   /* 毫秒级弹窗 */
    if (bits & APP_EVT_HR_DONE)   { /* 打印测量结果 */ }
}
```

这里没有 `vTaskDelay` 死等，而是"**谁先到算谁**"：LVGL 的下次处理时刻到了就渲染，
核 1 有事件就立刻处理，两头都不耽误。

> `lvgl_port_tick_update()` 用 `esp_timer_get_time()` 算时间增量再 `lv_tick_inc()`。
> 之所以不用 esp_timer 回调推进时基，是因为 esp_timer 的 Timer 任务跑在核 0——
> 万一界面被挪到别的核，`sys_time` 这个普通静态变量跨核就不可见（8.1 的 ②）。
> 放在界面任务自己手里，界面在哪个核都对。

---

## 6. 串口输出示例

上电后（节选）：

```
I (312) app_main: 启动: core0, 双核 FreeRTOS 手环工程
I (356) app_ipc: IPC 就绪: cmd=8 motion=16 ppg=64 temp=4
I (402) app_rtos: 芯片: esp32s3, 2 个核心, FreeRTOS v10.5.1
I (455) app_rtos: =============== 双核任务分工 ===============
I (462) app_rtos: CORE  TASK        PRIO   STACK   职责
I (470) app_rtos:    1  sensor       5     4096 B  传感器采集 100Hz(MPU6050/MAX30102/TMP117)
I (478) app_rtos:    1  algo         6     4096 B  计步/心率/血氧/体温算法
I (486) app_rtos:    1  sys          4     4096 B  时钟/久坐状态机/测量流程/命令处理
I (494) app_rtos:    1  comm         3     4096 B  数据打包上传(模拟 BLE)
I (502) app_rtos:    1  monitor      2     4096 B  双核负载与栈水位监控
I (510) app_rtos:    0  ui           6    12288 B  LVGL 界面渲染与触摸(与屏中断同核)
I (520) app_rtos: 6 个任务已创建, 调度器进入双核运行模式
I (546) task_sensor: 启动: core=1 prio=5, PPG 100Hz / ACC 50Hz / TEMP 1Hz
I (560) task_algo: 启动: core=1 prio=6, 基准步数 1240
I (580) task_sys: 启动: core=1 prio=4, 久坐 30 分钟/阈值 45 分钟
I (600) task_comm: 启动: core=1 prio=3, 等待同步通知
I (612) task_ui: 启动: core=0 prio=6, 与 RGB 屏中断同核
I (700) health_band: screen 800x480, scale 1.00
I (860) health_band: LVGL heap: 41% used, free 75000 B, biggest 73000 B
I (1050) task_sys: 收到命令: 开始测量(core0 → core1)
I (6100) task_sys: 测量结束: 成功  bpm=76  spo2=97  质量=82
I (6110) task_ui: [core0] 收到测量完成事件: bpm=76 spo2=97 质量=82
```

每 10 s 一次的监控表：

```
I (10800) rtos_mon: ================ 双核任务表 (统计窗口 10000 ms) ================
I (10810) rtos_mon: CORE  TASK             STATE PRIO  STACK_FREE   CPU%
I (10820) rtos_mon:    0  ui               B      6      6120 B    34.8
I (10870) rtos_mon:    0  ipc0             B     24      1024 B     0.3
I (10880) rtos_mon:    0  esp_timer        B     22      2804 B     0.6
I (10890) rtos_mon:    0  IDLE0            R      0       888 B    64.1
I (10830) rtos_mon:    1  sensor           B      5      3152 B     1.9
I (10840) rtos_mon:    1  algo             B      6      2984 B     2.4
I (10850) rtos_mon:    1  sys              B      4      3300 B     0.2
I (10860) rtos_mon:    1  comm             B      3      3216 B     0.0
I (10870) rtos_mon:    1  monitor          R      2      2840 B     0.1
I (10875) rtos_mon:    1  ipc1             B     24      1024 B     0.3
I (10910) rtos_mon:    1  IDLE1            R      0       896 B    95.1
I (10920) rtos_mon: CPU 合计: core0 99.8%  core1 100.0%  (单核 100% 为满, 含 IDLE 任务)
I (10930) rtos_mon: 队列积压: cmd=0/8  acc=0/16  ppg=1/64  temp=0/4
I (10940) rtos_mon: 内存: 内部剩余 182736 B(最低 168240 B), PSRAM 剩余 7864320 B, 任务数 13
```

从这张表可以直接验证几件事：

1. `ui` 的 **CORE 列是 0**，其余业务任务全是 1 → 双核分工生效；
2. `ui` 占 34.8%（5 Hz 全屏重绘的正常水平），`IDLE0` 还有 64.1% → 界面核有余量；
3. `sensor`/`algo`/`sys`/`comm` 加起来不到 5%，`IDLE1` 95% → 业务核非常闲，
   接真实 IIC 驱动、甚至加 BLE 协议栈都扛得住；
4. `STACK_FREE` 都在 2.8 KB 以上 → 栈给得够，不需要调大；
5. `ppg=1/64` → 算法跟得上采集，没有积压。

> 数值随屏幕内容与编译优化浮动，重点是 CORE 列与 `IDLE` 的分布。

---

## 7. 验收自检表

| # | 检查项 | 期望 |
| --- | --- | --- |
| 1 | 串口启动日志 | 打出 6 行任务表，`ui` 的 CORE 为 **0**，其余为 **1** |
| 2 | 10 s 后监控表 | 出现 `CORE` 列且 ui=0；`CPU 合计` 每核都接近 100% |
| 3 | 界面操作 | 左右滑动切页（在卡片/按钮上滑也行）、点页点、点按钮，响应无卡顿，画面不闪不撕裂 |
| 3b | 触摸手感 | 轻点按钮按下瞬间即高亮；慢速拖动也能切页；设置页拖滑块只调值不翻页 |
| 4 | 步数 | 每 90 s 周期里有 60 s 在"走"，步数持续增长（约 120 步/分钟） |
| 5 | 心率 | 心率页点"立即测量"→ 胶囊变倒计时 → 5 s 后出 bpm/SpO₂，串口打印"收到命令""测量结束""收到测量完成事件" |
| 6 | 久坐 | 开机约 1 分半弹窗；点"稍后 10 分钟"10 s 后再弹；点"已起身"后久坐清零 |
| 7 | 同步 | 每 5 分钟（`sync_interval_min`）打印一条 `同步 #n: 13 字节 ...` |
| 8 | LED | GPIO1 上的 LED 1 s 翻转一次 |
| 9 | 稳定性 | 连续运行 30 min，监控表里栈最低水位不下降、内存不持续减少 |

---

## 8. 常见问题

### 8.1 屏幕一直在闪 / 花屏（根因：界面与 RGB 屏中断不在同一个核）

这是本工程踩得最深的一个坑，值得完整记一遍——因为**表面症状像是三个不同的问题，
真正的根因只有一个**。

**现象**：串口日志一切正常（6 个任务都起来了、监控表连续打印几十秒不停、LVGL 堆占用 36%、
`msync=ESP_OK`、没有 panic），但屏幕上的画面持续闪烁，像是「新界面」和「白底/上一帧」在交替，
有时伴随撕裂、错位、残影。

**根因**：界面任务被绑在**核 1**，而 RGB 屏的 DMA/EOF 中断在**核 0**。

```
核 1  task_ui ── lv_timer_handler() 渲染 ──► 写 PSRAM 里的 RGB 帧缓冲
                                                    ▲
核 0  RGB DMA ISR ── 从同一块内存取像素 ────────────┘   读写不同核
```

RGB 屏的 DMA/EOF 中断是在 `esp_lcd_new_rgb_panel()` 里创建的，而这个调用发生在 `app_main`，
也就是核 0。界面的 `flush_cb` 把像素直接写进那块帧缓冲——**只有读写同核**，
才同时满足下面三条，任意一条被破坏都会闪：

| # | 破坏点 | 跨核时的具体表现 |
| --- | --- | --- |
| ① | **DCache 一致** | 核 1 的渲染结果先落在**核 1 的 DCache** 里，没立刻写回 PSRAM；核 0 的 ISR 读到的是 PSRAM 里的旧内容（`lcd_init()` 刷的白底）→ 画面时新时旧 |
| ② | **时基一致** | `lv_tick_inc()` 由 esp_timer 回调在核 0 执行，`lv_timer_handler()` 在核 1 读 `sys_time`（一个普通 `static uint32_t`）。两核 cache 不互通，LVGL 的时间会时走时停 → 刷新节奏错乱 |
| ③ | **帧切换有序** | 用了 `bounce_buffer_size_px`，帧缓冲的 `bb_fb_index` 只在帧结束中断里切换。核 1 在上一个 bounce 周期还没读完时就重写了缓冲区 → 半帧新半帧旧 |

**为什么原工程（`02_health_band_ui`）不闪**：原工程 `lv_timer_handler()` 直接跑在
`app_main`（核 0），渲染和 ISR 天然同核，①②③ 全部自动成立，所以这个坑从来不暴露。
**是我为了"双核分工更漂亮"把界面搬到核 1，一次性造出了这三个问题。**

**踩坑过程（反面教材，值得看）**：因为三个症状都是"闪"，我先按 ① 修（加 `esp_cache_msync()`）→ 还闪；
再按 ③ 修（加帧同步等待）→ 还闪；再按 ② 修（把时基挪到界面核本地推进）→ 还闪；
最后又怀疑 PSRAM 带宽（关掉 XIP from PSRAM）→ 还闪。四次都在**给症状打补丁**，
直到把界面搬回核 0，三个问题**同时消失**。

> 教训：**当同一个外设的缓冲区和中断跨核时，先问"该不该跨"，再问"怎么让跨核正确"。**
> ESP32-S3 的两个核各有独立 L1 DCache，硬件不保证一致；让相关代码同核，
> 比在每条路径上补 `msync` / 帧同步 / 时基同步要可靠得多，而且更省 CPU。

**最终修法**（`main/APP/rtos/app_ipc.h`）：把两个宏对调，界面回核 0，采集/算法搬去核 1。

```c
#define APP_CORE_UI     0       /* PRO_CPU: LVGL 界面, 与 RGB 屏中断同核 */
#define APP_CORE_ACQ    1       /* APP_CPU: 采集/算法/系统服务/通信/监控 */
```

任务表 `s_tasks[]` 只引用宏，不写死数字，所以改这一处就够了，任务创建代码一行都不用动。

**为什么 IDF 不帮你兜底**：`esp_lcd_panel_draw_bitmap()` 里只有这一句做写回

```c
// components/esp_lcd/rgb/esp_lcd_panel_rgb.c
if (rgb_panel->flags.fb_in_psram && !rgb_panel->bb_size) {
    esp_cache_msync(flush_ptr, bytes_to_flush, 0);
}
```

本板 `rgblcd.c` 用了 `bounce_buffer_size_px`（正点原子为了规避写 flash 时的屏幕抖动），
`bb_size != 0`，**整段写回被跳过**——它默认"调用者与中断同核"。

**保留的兜底措施**（同核后已非必需，但留着不影响，也方便以后真要跨核）：

1. `flush_cb` 里 `draw_bitmap()` 之前手动写回：

```c
if (esp_ptr_external_ram(color_map))
{
    size_t bytes = (size_t)lcddev.width * (size_t)lcddev.height * sizeof(lv_color_t);
    bytes = (bytes + 63u) & ~(size_t)63u;      /* esp_cache_msync 要求按 cache line 对齐 */
    esp_cache_msync(color_map, bytes, 0);      /* flags=0: 只写回, 不失效 */
}
```

2. 帧同步等待 `lcd_wait_frame_done()`：`draw_bitmap()` 之后等 `refresh_done_flag`
   （中断里置位）再返回，确保本帧确实被 DMA 读完，`bb_fb_index` 已经切走。

3. 时基由界面任务自己推进：`task_ui` 每轮循环调 `lvgl_port_tick_update()`，
   用 `esp_timer_get_time()` 算增量再 `lv_tick_inc()`，不再依赖 esp_timer 回调。

**顺带修掉的一个老 bug**（原工程就有，单核下无害、双核下致命）：

```c
/* ✗ 错: 第 4 个参数是"像素数", 不是字节数 */
lv_disp_draw_buf_init(&disp_buf, buf0, buf1, lcddev.width * lcddev.height * sizeof(lv_color_t));
/* ✓ 对 */
lv_disp_draw_buf_init(&disp_buf, buf0, buf1, (uint32_t)lcddev.width * (uint32_t)lcddev.height);
```

传成字节数后，`lv_refr.c` 里 `full_sized = (draw_buf->size == hor_res * ver_res)` 判为 false，
LVGL 会跳过 `while (draw_buf->flushing)` 那段"等上一帧刷完"的分支，
异步刷屏时直接重写还在被读的缓冲区。原工程 flush 是同步的，所以从没暴露。

**通用结论**：只要一个外设的**缓冲区**由 A 核写、而 **DMA/中断**在 B 核读，就必须在交出缓冲区前
`esp_cache_msync()`，同时自己保证时基与帧序。RGB 屏、摄像头、SDIO 大缓冲都适用。
但**能同核就同核**——这才是首选方案。

### 8.2 界面一操作就崩（`LoadProhibited` / `InstrFetchProhibited`）

几乎都是**多个任务同时调 LVGL**。本工程的约束是：

> 只有 `task_ui` 可以调用任何 `lv_xxx()`；其他任务想改界面，只能改数据 + 置事件位。

### 8.3 栈溢出（`***ERROR*** A stack overflow in task xxx`）

`CONFIG_FREERTOS_CHECK_STACKOVERFLOW_CANARY` 已打开，溢出会直接报任务名。
本工程栈分配：业务任务 4 KB、界面任务 12 KB。监控表里的 `STACK_FREE` 如果长期 < 512 B，
就把对应任务的栈加大（`app_rtos.c` 的 `s_tasks[]`）。

### 8.4 任务看门狗（`Task watchdog got triggered`）

说明某个任务长时间不让出 CPU。本工程里唯一可能出问题的是 `algo` 的 `while` 循环：
如果队列永远非空（采集比算法快太多），它就会一直跑。目前的保护是
`PPG_DRAIN_MAX = 16`，每轮最多消化 16 个点就回去发布/延时。

### 8.5 界面刷新太慢

`lv_timer_handler()` 一次全屏重绘 800×480 约 5~10 ms。如果接了更重的页面，
把 `ui_app.c` 里的 200 ms 刷新周期调大，或者只刷新变化区域（`lv_obj_invalidate()`）。

### 8.6 改了 `sdkconfig` 后编译报 `configUSE_TRACE_FACILITY` 未定义

监控任务依赖 `CONFIG_FREERTOS_USE_TRACE_FACILITY` 和
`CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS`（本工程 `sdkconfig` 已打开）。
如果关掉，`task_monitor.c` 会自动降级为只打印一句警告（代码里有 `#if` 保护）。

### 8.7 滑屏切不动页 / 触摸发黏（两处都得改）

这是两个**互相独立**的原因叠在一起，只改一个都还会觉得不灵。

**原因一：触摸驱动的采样节流（占七成）**

正点原子的 `gt9xxx_scan()` 里有一段：

```c
static uint8_t t = 0;
t++;
if ((t % 10) == 0 || t < 10) {   /* 空闲时每 10 次调用才真正读一次 IC */
    ... 读 GSTID / 读坐标 ...
}
```

那是给**裸机 `while(1)`** 设计的——主循环每秒调用上千次，节流 10 次才读一次也能到 100 Hz。
但 LVGL 是按自己的输入周期调用 `read_cb` 的：

```
有效采样率 = 1 / (LVGL 读周期 30 ms × 节流 10 次) = 3.3 Hz
```

后果有两个：手指按下后最多要 **300 ms** 才被看见；更致命的是节流期间 `tp_dev.sta` 保持原样，
**滑动过程中的位移被整段吞掉**，手势累计永远攒不到 50 px 阈值 → 怎么划都不切页。

修法：LVGL 侧的 `read_timer` 已经把频率限死了，驱动里必须**每次都读**，删掉 `t % 10`。

**原因二：手势事件不会冒泡（占三成）**

LVGL 的 `LV_EVENT_GESTURE` 只发给"手指按下时命中的那个对象"（`act_obj`），默认**不向上传递**。
本工程的层级是：

```
s_scr → s_page_area → 页面根节点(铺满) → 卡片(铺满) → 文字/按钮
```

页面根节点本身就铺满整个页面区，命中测试永远落在它或它的子对象上，
所以挂在 `s_page_area` 上的回调**一次都收不到**。

修法（`ui_app.c`）：给界面树里每个对象都打上 `LV_OBJ_FLAG_GESTURE_BUBBLE`，
LVGL 就会沿父链一路往上找（`lv_indev.c` 的 `indev_gesture()`）：

```c
lv_obj_t * gesture_obj = proc->types.pointer.act_obj;
while(gesture_obj && lv_obj_has_flag(gesture_obj, LV_OBJ_FLAG_GESTURE_BUBBLE)) {
    gesture_obj = lv_obj_get_parent(gesture_obj);
}
```

注意两点：
- **`s_scr` 自己不能带这个标志**，否则手势会被送到屏幕之上，回调照样收不到；
- **滑块/开关/圆弧要跳过**，它们本来就是让手指横着拖的，冒泡上去会变成"调亮度顺手翻页"。
  但光"跳过控件本身"还不够，见 **8.8**。

**顺带调的三个参数**（`lvgl_port.c`）：

| 参数 | 默认 | 改成 | 原因 |
| --- | --- | --- | --- |
| `read_timer` 周期 | 30 ms | **10 ms** | 100 Hz 采样，与 GT9xxx 报点率同量级 |
| `gesture_min_velocity` | 3 px | **1 px** | 单周期位移小于它就把手势累计清零；10 ms 周期下慢滑只有 2 px，会被判成"没动" |
| `gesture_limit` | 50 px | **30 px** | 800×480 屏上正常一划 200+ px，30 px 足够区分"滑动"和"点按" |

> 还有一条容易踩的：`lv_indev_wait_release()` 是必须的。松手时 LVGL 只要没发生滚动就会补发
> `LV_EVENT_CLICKED`，不锁住的话"在按钮上滑一下"会既切页又触发按钮。

---

### 8.8 拖滑块老是误翻页（第三处：命中区 + 冒泡链）

现象：在设置页拖"震动强度"条，十次里有三四次变成翻了一页，得再滑回来重来。

**为什么会误触**：设置页的结构是

```
行(row, 48 px, 带 GESTURE_BUBBLE) → 右侧控件容器(right, 高≈内容) → 滑块(6 px)
```

滑块的**外观**只有 6 px 高，手指接触面积却有 40 px 左右。所以真实按压点大多落在
`row` 上，而不是滑块上。此时：

1. 命中测试 `lv_indev_search_obj()` 得到 `act_obj = row`；
2. `row` 带着 `LV_OBJ_FLAG_GESTURE_BUBBLE`，手势一路冒到 `s_scr`；
3. `page_gesture_cb` 判定为切页 → 翻页。

也就是说，**"滑块自己不吃手势"只解决了一半问题**：手指根本没按到滑块，那半套逻辑压根没参与。

**修法一：把整行从冒泡链上摘掉（`ui_app.c`）**

`gesture_bubble_apply()` 递归遍历时，一旦发现子对象是拖动控件，就把**它的父容器连同再上一层**一起清掉标志：

```c
static void gesture_bubble_cut(lv_obj_t *obj)
{
    for (int i = 0; i < 2 && obj != NULL && obj != s_scr; i++)
    {
        /* 页面根节点铺满整个页面区, 一旦摘掉, 这一页就再也滑不动了 */
        if (lv_obj_get_parent(obj) == s_page_area) break;

        lv_obj_clear_flag(obj, LV_OBJ_FLAG_GESTURE_BUBBLE);
        obj = lv_obj_get_parent(obj);
    }
}
...
if (is_drag_widget(child))
{
    gesture_bubble_cut(obj);        /* 规则 ②: 容器 + 外面那层行 */
    continue;                       /* 规则 ①: 拖动控件自己也不往下走 */
}
```

清**两层**的原因就是上面那串层级：只清一层（`right`）时，落在"行里、容器外"那圈空白上的按压
仍然从 `row` 冒到页面根。清两层后整行是切页手势的**死区**——没按准滑块的结果是"什么都不发生"，
而不是突然跳页。循环用 `i < 2` 限住，不能无脑往上清：再往上就是页面根/屏幕，清了整页都滑不动；
里面还额外挡了一道"页面根节点永不摘除"，防止将来把滑块直接塞进卡片时把整页误杀。

**这里有个隐蔽的坑：`is_drag_widget()` 必须额外判 `CLICKABLE`。**
本工程的进度圆环 `ui_ring()` 也是 `lv_arc`，但它是纯装饰（旋钮层被删掉、`LV_OBJ_FLAG_CLICKABLE` 被清掉），
永远不可能成为 `act_obj`。如果把它也当成拖动控件，就会顺手把它所在的卡片和页面根一起摘出冒泡链，
表现为"运动页/心率页怎么滑都不翻页"：

```c
static bool is_drag_widget(lv_obj_t *obj)
{
    if (!lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE)) return false;
    return lv_obj_check_type(obj, &lv_slider_class)
        || lv_obj_check_type(obj, &lv_switch_class)
        || lv_obj_check_type(obj, &lv_arc_class);
}
```

**修法二：把滑块的有效触摸区放大到 46 px（`ui_page_settings.c`）**

```c
static void slider_enlarge_hit(lv_obj_t *slider)
{
    lv_obj_set_ext_click_area(slider, ui_px(20));   /* 6 px + 20×2 = 46 px */
}
```

`lv_obj_set_ext_click_area()` 写的是 `spec_attr->ext_click_pad`，只参与命中判定，
**不改外观、不改布局**（`lv_obj_get_click_area()` 在 `coords` 上四边各加 `ext_click_pad`，
`lv_obj_hit_test()` 再用它判点是否命中）。LVGL 的 `lv_slider_constructor()` 自己也会设 8 dp，
所以这一句是覆盖它。

**这里有个坑**：`lv_indev_search_obj()` 只有在触点落进**父对象 `coords`** 时才继续往下找子对象：

```c
/* lv_indev.c:312 */
if(_lv_area_is_point_on(&obj->coords, &p_trans, 0) || lv_obj_has_flag(obj, LV_OBJ_FLAG_OVERFLOW_VISIBLE)) {
    for(i = child_cnt - 1; i >= 0; i--) { /* 逆序遍历, 后加的在上层, 先命中 */ }
}
```

右侧控件容器原本是 `LV_SIZE_CONTENT`，高度只有内容那么高（约 28 px），而滑块扩出来的命中区是 46 px。
**多出来的那 18 px 落在容器外面，搜索根本不会往下走**，扩了也白扩。所以 `setting_row()` 里
把容器高度改成"整行高减 2"（行自带 1 px 下边框，再留 1 px 余量）：

```c
lv_obj_set_size(right, LV_SIZE_CONTENT, ui_px(ROW_H - 2));
```

子对象本来就是 `LV_FLEX_ALIGN_CENTER` 居中对齐，所以外观一点没变。

| 改的地方 | 文件 | 作用 |
| --- | --- | --- |
| `gesture_bubble_cut()` 清两层 | `ui_app.c` | 整行成为切页手势死区，没按准也不会翻页 |
| `is_drag_widget()` 加 `CLICKABLE` 判断 | `ui_app.c` | 别把装饰用的进度圆环当成拖动控件，否则那四页滑不动 |
| `slider_enlarge_hit()` 扩 20 px | `ui_page_settings.c` | 滑块有效触摸高度 6 → 46 px |
| `right` 容器拉成整行高 | `ui_page_settings.c` | 让上一条扩出来的命中区真的能被搜索到 |
| 开关也扩 10 px | `ui_page_settings.c` | 抬腕亮屏开关 60×32 → 80×52，更好点 |

**自检**：拖滑块 10 次，应当 0 次翻页；在"震动强度"这四个字上左右划，也不该翻页（这是行死区）；
在其它行（如"关于"）上左右划，仍然要能正常切页；**运动/心率/体温/久坐这四页有进度圆环，也必须还能正常切页**
——如果这四页滑不动，说明 `is_drag_widget()` 少了 `CLICKABLE` 判断，把装饰圆环当成拖动控件了。

---

## 9. 怎么扩展

### 9.1 加一个任务

在 `app_tasks.h` 加原型，写 `task_xxx.c`，然后在 `app_rtos.c` 的 `s_tasks[]` 里加一行：

```c
{ "ble", task_ble, 4096, 3, APP_CORE_ACQ, "BLE 协议栈" },
```

不需要改任何创建代码。

### 9.2 加一条跨核命令

1. `app_ipc.h` 的 `app_cmd_id_t` 加枚举值；
2. 界面侧 `app_cmd_post(APP_CMD_XXX, arg, 0)`；
3. `task_sys.c` 的 `handle_cmd()` 里加 `case`。

### 9.3 把模拟数据换成真实传感器

只改 `sensor_sim.c` 的三个函数（见 `01_关键函数说明.md` 2.5 节），
算法、数据层、界面、任务框架都不用动。

### 9.4 把界面放到核 1（**不建议**，除非你真的想清楚了）

本工程界面刻意放在核 0，因为 RGB 屏中断在核 0。如果非要搬到核 1，
改 `app_ipc.h` 里两个宏的值即可（`APP_CORE_UI` 与 `APP_CORE_ACQ` 对调）：

```c
#define APP_CORE_UI     1
#define APP_CORE_ACQ    0
```

但要先接受三个后果，并且逐条自己保证（详见 8.1）：
DCache 一致（`flush_cb` 里 `esp_cache_msync()`）、
时基一致（`lv_tick_inc()` 必须在界面核本地推进，不能用 esp_timer 回调）、
帧序一致（`draw_bitmap()` 后必须等 `lcd_wait_frame_done()` 再返回）。
三条里漏一条，屏幕就会闪。
