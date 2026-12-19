# 架构设计

本文档回答三个问题：**系统由哪些层组成、数据怎么流动、为什么这样分层**。
需求与课程安排见 `README.md`，接线见 `docs/pinout.md`，协议见 `docs/protocol.md`。

---

## 1. 分层视图

```mermaid
flowchart BT
    common["hb_common<br/>DTO · Event · Settings · 接口"]
    hal["hb_hal<br/>I2CBus · SpiBus · Gpio · Ledc"]
    driver["hb_driver<br/>MPU6050 · MAX30102 · TMP117"]
    service["hb_service<br/>Step · Sedentary · Vital · Record"]
    ui["hb_ui<br/>theme · fonts · widgets"]
    app["hb_app<br/>AppController · ScreenManager"]
    main["main<br/>app_main"]

    hal --> common
    driver --> hal
    driver --> common
    service --> common
    ui --> common
    app --> service
    app --> ui
    app --> driver
    main --> app
```

箭头表示“依赖”。`hb_service` 只依赖 `hb_common`，所以它能在 PC 上编译、跑单测，不需要 FreeRTOS 与 ESP-IDF。

### 组件职责

| 组件 | 放什么 | 不放什么 |
| --- | --- | --- |
| `hb_common` | `ImuFrame`、`PpgSample`、`MinuteRecord`、`Event`、`Settings`、`IClock`、`IRecordStore` | 任何 `esp_*`、`lv_*` |
| `hb_hal` | I2C 总线单例、SPI、GPIO、PWM、NVS 封装 | 器件寄存器、业务判断 |
| `hb_driver` | 具体器件的初始化、量纲转换、FIFO 读取 | LVGL、业务状态机 |
| `hb_service` | 计步、久坐、PPG、记录、同步 | GPIO、`lv_*`、具体驱动类 |
| `hb_ui` | 主题、字体、通用控件 | 业务逻辑 |
| `hb_app` | 页面栈、事件路由、组件装配 | 寄存器操作 |

### 三条硬规则

1. `hb_ui` 不出现 `i2c_`、`esp_`。
2. `hb_driver` 不出现 `lv_`。
3. `hb_service` 不 include `driver/`，不直接操作 GPIO。

由 `tools/check_layers.py` 做静态检查，GitHub Actions 与本地提交前都应通过。

---

## 2. 运行时设计（目标形态）

> 下表是完整多任务架构的目标值，不是现状。当前根固件由 `esp_lvgl_port` 建 UI 任务，
> 主循环先调用 `AppController::tick()` 推进久坐计时/震动策略，再调用 `UiBridge::tick()` 刷新界面；尚未创建下表全部业务任务。

| 任务 | 优先级 | 核心 | 栈 | 周期 | 职责 |
| --- | --- | --- | --- | --- | --- |
| `imu_task` | 5 | 1 | 6 KB | 20 ms | 读 MPU6050，发布 `ImuFrame` |
| `ppg_task` | 4 | 1 | 6 KB | 10 ms | 读 FIFO，发布 `PpgSample` |
| `temp_task` | 2 | 1 | 4 KB | 1 s | 读 TMP117，滑动平均 |
| `ui_task` | 3 | 0 | 8 KB | 16–33 ms | LVGL 事务、页面刷新 |
| `record_task` | 1 | 0 | 4 KB | 60 s | 聚合记录、写 LittleFS |
| `sync_task` | 2 | 0 | 6 KB | 5 min | Wi-Fi 同步、游标 |
| `button_task` | 3 | 0 | 3 KB | 10 ms | 消抖、短按/长按 |

### 2.1 马达与久坐提醒的真实链路

```text
LEDC PWM ── HapticOutput 适配 ── HapticService ── AppController::tick()
                                      │                   ^
设置页改档 ── UiBridge::setVibration ─┘                   │ 单调时钟 / 板载步数
                        │                          SedentaryService ── Alert / AlertCleared ── EventBus
                        └─ 150 ms 反馈                           │                       │
                                                           久坐震动节奏             UI 事件队列 → 弹窗
```

- 硬件细节只在 `components/hb_bsp/VIB`；`hb_service/HapticService` 只决定强度/时长/节奏，可在主机用假马达测试；UI 与硬件之间由 `main/ui_port.cpp` 注入适配器，不把 `esp_*` 或 `vib_*` 写进界面层。
- `AppController::begin()` 执行 300 ms 自检并默认切到已佩戴；当前硬件没有戴脱传感器，后续接入后改由真实佩戴状态控制。`tick()` 用单调时钟追平每个整分钟，把板载累计步数分别喂给久坐状态机和 `StepService`（步频/活跃分钟），按本地小时驱动免打扰，并把 `Alerting` 状态同步给震动策略。
- 固件按界面一致的 UTC+8 本地小时驱动免打扰；系统时间尚未同步时传 `-1`，不会把 1970 年误当成夜间时段。系统时间同步后，22:00–07:00 自动进入 `Quiet`。
- 进入久坐提醒时震动策略发两次 250 ms 脉冲（间隔 150 ms），停 1800 ms 后重复。服务离开 `Alerting` 后立即 `stop()`，覆盖起身、稍后、超时、30 步活动、摘下和免打扰。
- `SedentaryService` 通过 `EventBus` 发布 `Alert` 和 `AlertCleared`；两者都在 `ui_port` 订阅后投进 UI 队列。`Alert` 打开弹窗，`AlertCleared` 仅关闭同类型弹窗，显示层不直接调业务服务。
- `AppController::stateMutex()` 是业务状态锁：主循环 `tick()` 与 LVGL 任务里的 `UiBridge` 按钮/模型回调共用。`UiBridge::tick()` 只在读模型时短暂持锁，不在等待 LVGL 锁期间持有，避免锁反转。
- 马达运行时 `imu_sample` 给 `StepDetector::muteFrom()` 续期，屏蔽时长 0.30 s，覆盖震动及停振后的计步干扰。设置档位由 0–3 映射到 0/35/70/100%，实际 PWM 为 10 kHz / 10 bit。

并发约束：

- 中断里不调用 LVGL、不动态分配内存；
- 持有 I2C 锁时不等队列/信号量；
- UI 任务里不做阻塞式文件写入；
- 跨任务只传值或小结构体，不传指针。

---

## 3. 数据流

```mermaid
sequenceDiagram
    participant IMU as imu_task
    participant STEP as StepService
    participant BUS as EventBus
    participant SED as SedentaryService
    participant UI as ui_task
    participant REC as record_task

    loop 50 Hz
        IMU->>STEP: ImuFrame
    end
    STEP->>BUS: Event{Step}
    BUS->>SED: Step
    BUS->>UI: Step（1 s 节流）
    SED->>BUS: Event{Alert}
    BUS->>UI: Alert（弹窗 + 马达）
    REC->>REC: 每分钟聚合一条 MinuteRecord
```

要点：

- 采集与算法分离，队列削峰；
- UI 刷新节流到 1 s，50 Hz 直接刷屏会闪烁；
- 马达震动期间与之后 300 ms 暂停计步，避免“自己把自己震出一步”。

---

## 4. 久坐状态机

```mermaid
stateDiagram-v2
    [*] --> WearOff
    WearOff --> Active: 确认佩戴
    Active --> Sitting: 开始静坐计时
    Sitting --> Alerting: 达到阈值
    Alerting --> Active: 已起身 / 30 步
    Alerting --> Snoozed: 稍后 10 min
    Snoozed --> Alerting: 到点且次数 < 3
    Active --> Quiet: 进入 22:00–07:00
    Quiet --> Active: 离开免打扰
    Alerting --> Quiet: 进入免打扰
    Sitting --> WearOff: 摘下
    Active --> WearOff: 摘下
    Alerting --> WearOff: 摘下
```

| 状态 | 含义 | 界面 |
| --- | --- | --- |
| `WearOff` | 未佩戴，停止计时 | 表盘提示“未佩戴” |
| `Active` | 佩戴且活动正常 | 久坐页显示 0 |
| `Sitting` | 正在累计久坐分钟 | 倒计时/圆弧 |
| `Alerting` | 已触发提醒，等待处理 | 全屏弹窗 + 马达 |
| `Snoozed` | 用户选择稍后 | 倒计时 10 min |
| `Quiet` | 免打扰时段，只计时不提醒 | 显示“明早提醒” |

规则细节：

- 有效活动 = 5 min 内步数 ≥ 30 或达到中等活动强度；
- 稍后最多 3 次；超过后仍保持提醒，仅“已起身”或有效活动能结束本次提醒，不会静默丢掉马达；
- 提醒 60 s 无操作自动视为“稍后”；
- 计时用单调时钟，改系统时间不能绕过提醒。

---

## 5. 存储与协议

- 设置、游标、校准参数 → NVS；
- 分钟记录 → LittleFS，按天分文件，16 字节定长；
- 同步 → TCP + JSON Lines，`(deviceId, ts)` 幂等。

字段定义见 `docs/protocol.md`。

---

## 6. 关键决策（ADR）

### ADR-001 双构建，而不是两套工程

- **决定**：根 `CMakeLists.txt` 用 `TASK_HOST` 分流；主机模式编译 `hb_common` + `hb_service` + `tests/host`。
- **理由**：算法调参需要秒级反馈；两套工程必然不同步。
- **代价**：`hb_service` 必须保持“无 IDF 依赖”，日志、时钟都要走接口。

### ADR-002 组件统一加 `hb_` 前缀

- **决定**：目录名 `hb_hal`、`hb_driver` 等。
- **理由**：ESP-IDF 已有 `hal`、`driver` 组件，同名会遮蔽官方组件，`driver/i2c_master.h` 会直接找不到。
- **代价**：目录名比逻辑层名长，但 include 路径仍是 `hal/i2c_bus.h`。

### ADR-003 增加 `hb_common`

- **决定**：DTO、事件、设置、接口放独立组件。
- **理由**：让 `hb_service` 可以脱离硬件编译；否则单测跑不起来。
- **代价**：多一层目录；禁止把业务逻辑塞进 `common`。

### ADR-004 显示/触摸做接口，后端二选一

- **决定**：`DisplayDriver` / `TouchDriver` 抽象，SPI 与 RGB 各一个后端。
- **理由**：文档写 SPI + FT6236，实物资料是 RGB + GT9xxx，先抽象再定后端，避免 P1 返工。
- **状态**：接口已定义，后端 TODO(P1)。

### ADR-005 EventBus 同步回调

- **决定**：`publish()` 在调用者线程直接调用订阅者，不加队列、不分配内存。
- **理由**：50 Hz 下避免堆分配与延迟；实现简单，便于教学。
- **约束**：订阅者必须快速返回；禁止在回调里 `subscribe` / `unsubscribe`（会死锁）。

### ADR-006 主机测试不引入第三方框架

- **决定**：`tests/host/framework.h` 自带极简断言，不依赖 GTest/doctest。
- **理由**：机房可能断网，`FetchContent` 会卡在 configure；单头零依赖最稳。
- **代价**：功能少（只有 `CHECK`/`CHECK_EQ`），复杂断言需自己补。

---

## 7. TODO 地图

| 阶段 | 文件/目录 | 内容 |
| --- | --- | --- |
| P1 | `components/hb_driver/` | 显示、触摸后端；点屏与坐标映射 |
| P2 | `components/hb_service/sensor_hub.*` | 采样任务、队列、自检 |
| P3 | `components/hb_service/step_service.cpp` | CSV 回放调参、马达屏蔽 |
| P3 | `components/hb_service/sedentary_service.cpp` | 免打扰、稍后边界 |
| 已完成 | `hb_bsp/VIB`、`hb_service/haptic_service.cpp` | EGG 马达内置、自检/调档反馈、久坐提醒震动、停振与计步屏蔽 |
| P4 | `components/hb_ui/`、`components/hb_app/screens/` | 六页面、字体、弹窗 |
| P5 | `components/hb_service/record_store.*` | LittleFS、游标、NVS |
| P5 | `main/app_main.cpp` | 看门狗、任务创建 |
| P6 | 独立 Qt 仓库 | SQLite、曲线、CSV |

---

## 8. 扩展点

- 换传感器：实现 `hb_driver` 的新类，改工厂，`hb_service` 不动。
- 换久坐规则：实现 `SedentaryPolicy`，注入 `SedentaryService`。
- 换屏幕：实现 `DisplayDriver`，页面代码不动。
- 换存储：实现 `IRecordStore`，业务代码不动。
