/**
 * @file    temp_sample.cpp
 * @brief   温度传感器 TMP117 的采样任务：5 Hz 采样，界面约 1 s 刷新一次。
 *
 * ===========================================================================
 * 实际接线（在 DNESP32S3 样机上打通并实测出数）
 * ===========================================================================
 *   TMP117 VDD(红) → 3V3        TMP117 GND(黑) → GND
 *   TMP117 SDA(白) → IO19       TMP117 SCL(蓝) → IO20
 *   ALT(黄) 悬空；本模块无 ADD0，地址固定 0x48
 *
 * ★ 为什么非要用 IO19/IO20（改线/换板前先读这段）★
 *   1) 这块板排针（P1）上除 GND 外的 20 个脚，在本固件里已经全被占死：
 *      RGB 屏 3~18/21/45~48（屏是活的，动它立刻花屏）、八线 PSRAM 35~37
 *      （动了就死机）、原生 USB 19/20。没有"看起来空着就能用"的脚。
 *   2) ESP32-S3 只有 2 个 I2C 控制器，41/42（XL9555 等板载器件）和 38/39
 *      （GT9xxx 触摸 + MPU6050）都被占满，开不出第三条硬件总线。
 *   3) 于是只剩 IO19/IO20 —— 原生 USB 的 D-/D+。本工程烧录与日志全走 CH340 的
 *      UART0（IO43/44），原生 USB 从没用过，这两个脚可以当普通 GPIO。
 *   代价是放弃原生 USB 口，对我们这个工程没有损失。
 *
 * ★ 这套方案的前提（缺任何一条都会"突然读不到温度"）★
 *   a. sdkconfig 必须关掉 USB-Serial-JTAG 副控制台，否则 USB 外设会占住 19/20：
 *        CONFIG_ESP_CONSOLE_SECONDARY_NONE=y
 *        # CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG is not set
 *        # CONFIG_USJ_ENABLE_USB_SERIAL_JTAG is not set
 *      （已写进受版本管理的 sdkconfig.defaults；sdkconfig 本身被 .gitignore 忽略，
 *        换机器/清缓存后请确认这三行还在）
 *   b. **原生 USB-C 那个口不能插电脑**：插上主机会驱动 19/20，I2C 立即失效。
 *      烧录与看日志一律用 CH340 那个口（本机是 COM9）。
 *   c. VDD 只能接 3.3V，绝不能接 5V（模块上拉会把 I2C 电平抬到 VDD，
 *      ESP32-S3 的 IO 不耐 5V）。
 *
 * 为什么是"软件 I2C"：硬件总线一条都腾不出来；而 TMP117 每 124 ms 才更新一次、
 *   每次只读 2 字节，100 kHz 的 GPIO 位翻转完全够用。
 *
 * 候选脚位（开机自动识别，SDA/SCL 接反也能自己纠正）：
 *   IO0 / IO2 / IO11 / IO12 / IO13 / IO19 / IO20 / IO40
 *   现场换线不用改代码、不用重烧：任务每 2 秒把候选脚两两组合探一次 0x48，
 *   找到就打印 "自动识别到 TMP117(0x48)：SDA=xx SCL=xx"。
 *
 * 排障顺序（日志会直接指出断在哪一步）：
 *   1) 有 "自动识别到 TMP117(0x48)" → 总线通；
 *   2) Device_ID(0x0F) 低 12 位应为 0x0117（TMP116 是 0x0116，也接受）；
 *   3) 软复位 → 等 EEPROM_BUSY → 写配置 0x0020（连续转换 15.5 ms × 8 ≈ 124 ms）→ 回读校验；
 *   4) 每 200 ms 读一次，服务层 5 点平均 ≈ 1 s 刷新一次屏幕；
 *   5) 一直报"候选脚位里没有应答"时按顺序查：3.3V 有没有 → 线是否落在候选脚上 →
 *      原生 USB 口是不是被插了线 → sdkconfig 里那三行 USB-Serial-JTAG 是不是又被改回来了。
 */

#include <atomic>
#include <cstdint>

#include "driver/tmp117.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/soft_i2c.h"
#include "service/temp_service.h"

namespace {

const char* kTag = "temp";

constexpr uint8_t kAddr = 0x48; /* 本模块无 ADD0 脚，固定 0x48 */

/* 候选脚位：本固件没有占用、可自由使用的脚。
   已排除：屏 3~18 / 21 / 45~48、八线 PSRAM 33~37、串口 43/44、
   触摸 38/39、板载 I2C0 41/42、板载 LED 1。
   IO19/IO20 是原生 USB 的 D-/D+：本工程烧录和日志都走 CH340(UART0)，
   且 sdkconfig 已关闭 USB-Serial-JTAG 副控制台，所以它们可以当普通 GPIO。
   现场接线只要落在这几个脚里的任意两个上，开机扫描就会把这一对找出来
   （SDA/SCL 接反也能自动纠正）。 */
constexpr gpio_num_t kCandidates[] = {GPIO_NUM_0,  GPIO_NUM_2,  GPIO_NUM_11, GPIO_NUM_12,
                                      GPIO_NUM_13, GPIO_NUM_19, GPIO_NUM_20, GPIO_NUM_40};
constexpr uint32_t kBusHz = 100000; /* 100 kHz：一次两字节读约 0.5 ms */

constexpr uint32_t kStartDelayMs = 3000; /* 等原生 USB 重新枚举、板级初始化完成 */
constexpr uint32_t kPeriodMs = 200;      /* 5 Hz 采样，服务层 5 点平均约 1 s */
constexpr uint32_t kRetryMs = 2000;      /* 扫描失败的重试间隔 */
constexpr int64_t kLogEveryMs = 5000;    /* 正常运行时的日志节流 */

/* 界面线程只读这两个原子量，绝不碰 I2C */
std::atomic<int32_t> g_tempX100{0};
std::atomic<bool> g_valid{false};

/* 只由采样任务访问，不需要加锁 */
hb::SoftI2c g_bus;
hb::TempService g_service;

/// 在候选脚位里两两组合探测 0x48，找到就把它留给 g_bus 用。
bool selectBus() {
    int tried = 0;
    for (gpio_num_t sda : kCandidates) {
        for (gpio_num_t scl : kCandidates) {
            if (sda == scl) {
                continue;
            }
            ++tried;
            if (g_bus.begin(sda, scl, kBusHz) != ESP_OK) {
                continue;
            }
            if (g_bus.probe(kAddr)) {
                ESP_LOGI(kTag, "自动识别到 TMP117(0x%02X)：SDA=%d SCL=%d（第 %d 组）", kAddr,
                         static_cast<int>(sda), static_cast<int>(scl), tried);
                return true;
            }
            g_bus.end();
        }
    }
    ESP_LOGW(kTag, "候选脚位里没有应答：共试了 %d 组（0/2/11/12/13/40 两两组合）", tried);
    return false;
}

void printWiringHint(unsigned attempt) {
    /* 完整排查清单只在第 1、11、21… 次失败时打，其余每 2 秒一行，
       否则串口会被每轮 30 组的扫描日志刷满。 */
    if (attempt % 10 != 1) {
        ESP_LOGW(kTag, "仍未找到 TMP117(0x%02X)（第 %u 轮），持续重扫中", kAddr, attempt);
        return;
    }
    ESP_LOGE(kTag, "没找到 TMP117(0x%02X)，%u ms 后重试。先查：", kAddr,
             static_cast<unsigned>(kRetryMs));
    ESP_LOGE(kTag, "  1) VDD 是否接 3.3V（不要接 5V），GND 是否与板子共地；");
    ESP_LOGE(kTag, "  2) SDA/SCL 是否接在候选脚上：IO0 / IO2 / IO11 / IO12 / IO13 / IO40；");
    ESP_LOGE(kTag, "     （屏占 3~18/21/45~48，触摸占 38/39，PSRAM 占 33~37，"
                   "串口 43/44，USB 19/20，这些不要接）");
    ESP_LOGE(kTag, "  3) 两根线接反也没关系，扫描会自己试过来；");
    ESP_LOGE(kTag, "  4) 模块蓝线=SCL、白线=SDA、红线=VDD、黑线=GND、黄线(ALT)悬空；");
    ESP_LOGE(kTag, "  5) 接上 3V3 后，模块上的 SDA/SCL 对 GND 应约 3.3V（板载 4R7 上拉）。");
}

void sampleTask(void*) {
    vTaskDelay(pdMS_TO_TICKS(kStartDelayMs));

    /* 现场换线不用重烧固件：扫不到就一直重扫 */
    unsigned attempt = 0;
    while (!selectBus()) {
        printWiringHint(++attempt);
        vTaskDelay(pdMS_TO_TICKS(kRetryMs));
    }

    hb::Tmp117 sensor(g_bus, kAddr);
    while (!sensor.begin()) {
        printWiringHint(++attempt);
        vTaskDelay(pdMS_TO_TICKS(kRetryMs));
    }

    /* 丢弃上电后的第一份读数（寄存器刚填值） */
    hb::Tmp117::Sample warmup{};
    sensor.read(warmup);
    vTaskDelay(pdMS_TO_TICKS(50));

    ESP_LOGI(kTag, "开始采样：地址 0x%02X（SDA=%d SCL=%d 软件 I2C），%u ms 一次，界面约 1 s 刷新",
             kAddr, static_cast<int>(g_bus.sda()), static_cast<int>(g_bus.scl()),
             static_cast<unsigned>(kPeriodMs));

    TickType_t lastWake = xTaskGetTickCount();
    int64_t lastLogMs = -kLogEveryMs;
    int failStreak = 0;

    for (;;) {
        hb::Tmp117::Sample sample{};
        const bool ok = sensor.read(sample) && sample.valid;

        g_service.push(sample.celsius, ok);
        g_valid.store(g_service.valid(), std::memory_order_relaxed);
        g_tempX100.store(g_service.celsiusX100(), std::memory_order_relaxed);

        if (!ok) {
            ++failStreak;
            /* 只在首次和每 50 次（约 10 s）打一条，避免刷屏 */
            if (failStreak == 1 || (failStreak % 50) == 0) {
                ESP_LOGW(kTag, "读数无效（连续 %d 次）：%s", failStreak,
                         sample.valid ? "I2C 读失败" : "读到 0x8000 或超出 -55~150 ℃");
            }
        } else {
            failStreak = 0;
            const int64_t nowMs = esp_timer_get_time() / 1000;
            if (nowMs - lastLogMs >= kLogEveryMs) {
                lastLogMs = nowMs;
                ESP_LOGI(kTag, "raw=%d  %.2f ℃（平滑 %d 点，DATA_READY=%d）", sample.raw,
                         static_cast<double>(g_service.celsius()), g_service.sampleCount(),
                         sample.dataReady ? 1 : 0);
            }
        }

        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(kPeriodMs));
    }
}

}  // namespace

/* ---- 给 ui_port.cpp 用的 C 接口（与 imu_sample.cpp 的 hb_imu_steps() 同一套路） ---- */

extern "C" int32_t hb_temp_x100(void) { return g_tempX100.load(std::memory_order_relaxed); }

extern "C" bool hb_temp_valid(void) { return g_valid.load(std::memory_order_relaxed); }

extern "C" void hb_start_temp_sampling(void) {
    /* 优先级 2、栈 6144、绑 core 1：与 docs/architecture.md 里 temp_task 的规划一致。
       栈比 4 KB 大一档：采样日志里有 %f，浮点格式化是栈大户。 */
    xTaskCreatePinnedToCore(sampleTask, "temp_sample", 6144, nullptr, 2, nullptr, 1);
}