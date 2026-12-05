/**
 * @file    temp_sample.cpp
 * @brief   温度传感器 TMP117 的采样任务：5 Hz 采样，界面约 1 s 刷新一次。
 *
 * 接线（脚位自动识别，见下）：
 *   TMP117 VDD → 3V3          TMP117 GND → GND
 *   TMP117 SCL → 候选脚之一    TMP117 SDA → 另一个候选脚
 *   ALT 悬空；这块 GY-117 没有 ADD0 脚，地址固定 0x48
 *
 * 候选脚位 = 本固件没占用、ESP32-S3 上可自由使用的脚：
 *   IO0 / IO2 / IO11 / IO12 / IO13 / IO40
 * 开机时任务把这几对脚两两组合探测 0x48，找到就用那一对（SDA/SCL 接反也能纠正），
 * 日志会打印最终选中的两个脚号。已排除：屏 3~18/21/45~48、触摸 38/39、
 * 八线 PSRAM 33~37、串口 43/44、USB 19/20、板载 I2C0 41/42、LED 1。
 *
 * 为什么是"软件 I2C"而不是硬件总线：
 *   - ESP32-S3 只有 2 个 I2C 控制器：I2C_NUM_0 = GPIO41/42（XL9555 等板载器件，
 *     `xl9555_init()` 时建好），I2C_NUM_1 = GPIO38/39（GT9xxx 触摸），**第三条开不出来**；
 *   - 38/39 也没引到排针，P1 排针上除 IO13 外全是 RGB 屏数据线。
 *   TMP117 每 124 ms 才更新一次、每次只读 2 字节，GPIO 位翻转完全够用。
 *
 * ★ 不要怎么办 ★
 *   - 别接 P1 的 IO6/IO7（本固件里是 RGB 屏的 B7/B6）；样例工程 38_tmp117 用
 *     IO6/IO7 是"一器件一总线"的 Demo，前提与本固件不同；
 *   - 别给 VDD 接 5 V（模块上拉会把 I2C 电平抬到 5 V，S3 的 IO 不耐 5 V）；
 *   - 接好线后**不要再往 SPLCD 座插 2.4 寸 SPI 屏**，两者会抢 IO11/IO12。
 *
 * 验证顺序（哪一步断了日志会直接指出）：
 *   1) 看到 "软件 I2C 就绪：SDA=11 SCL=12"；
 *   2) 探到 0x48（地址无应答说明线没通或 SDA/SCL 反了）；
 *   3) Device_ID(0x0F) 低 12 位应为 0x0117（TMP116 是 0x0116，也接受）；
 *   4) 软复位 → 等 EEPROM_BUSY → 写配置 0x0020（连续转换，15.5 ms × 8 ≈ 124 ms）→ 回读校验；
 *   5) 每 200 ms 读一次，服务层 5 点平均 ≈ 1 s 更新一次屏幕。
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