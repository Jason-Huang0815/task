/**
 * @file    temp_sample.cpp
 * @brief   温度传感器 TMP117 的采样任务：5 Hz 采样，界面约 1 s 刷新一次。
 *
 * 接线（当前实物）：
 *   TMP117 VDD → SPLCD 座的 3V3      TMP117 GND → GND（板边 / 摄像头排针的 GND）
 *   TMP117 SCL → SPLCD 座的 SCL（GPIO12）
 *   TMP117 SDA → SPLCD 座的 SDA（GPIO11）
 *   ALT 悬空；这块 GY-117 没有 ADD0 脚，地址固定 0x48
 *
 * 为什么是"软件 I2C + 11/12"，而不是并到触摸的 38/39：
 *   - ESP32-S3 只有 2 个 I2C 控制器：I2C_NUM_0 = GPIO41/42（XL9555 等板载器件，
 *     `xl9555_init()` 时建好），I2C_NUM_1 = GPIO38/39（GT9xxx 触摸），
 *     **开不出第三条硬件总线**；
 *   - 38/39 没有引到任何排针上，P1 排针里除 IO13 外全被 RGB 屏数据线占用；
 *   - 2.4 寸 SPI 屏座（丝印 SPLCD：RST/DC/SDA/CS/3V3/SCL）上的 SDA/SCL 就是
 *     IO11/IO12，RGB 方案下完全空闲，座子上还有 3V3，四根线可一次插完。
 *   TMP117 每 124 ms 才更新一次数据、每次只读 2 字节，GPIO 位翻转完全够用。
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

/* SPLCD 座（2.4 寸 SPI 屏接口）上的两根：SDA 丝印对应 MOSI/GPIO11，
   SCL 丝印对应 SCK/GPIO12。这两个脚在 RGB 屏方案下是空闲的。 */
constexpr gpio_num_t kSdaGpio = GPIO_NUM_11;
constexpr gpio_num_t kSclGpio = GPIO_NUM_12;
constexpr uint32_t kBusHz = 100000; /* 100 kHz：一次两字节读约 0.5 ms */

constexpr uint32_t kStartDelayMs = 3000; /* 等原生 USB 重新枚举、板级初始化完成 */
constexpr uint32_t kPeriodMs = 200;      /* 5 Hz 采样，服务层 5 点平均约 1 s */
constexpr uint32_t kRetryMs = 2000;      /* 初始化失败的重试间隔 */
constexpr int64_t kLogEveryMs = 5000;    /* 正常运行时的日志节流 */

/* 界面线程只读这两个原子量，绝不碰 I2C */
std::atomic<int32_t> g_tempX100{0};
std::atomic<bool> g_valid{false};

/* 只由采样任务访问，不需要加锁 */
hb::SoftI2c g_bus;
hb::TempService g_service;

void printWiringHint() {
    ESP_LOGE(kTag, "TMP117(0x%02X) 初始化失败，%u ms 后重试。先查：", kAddr,
             static_cast<unsigned>(kRetryMs));
    ESP_LOGE(kTag, "  1) VDD 是否接 3.3V（不要接 5V），GND 是否与板子共地；");
    ESP_LOGE(kTag, "  2) SCL 是否接 SPLCD 座的 SCL 脚（GPIO12），"
                   "SDA 是否接 SDA 脚（GPIO11），两根别反；");
    ESP_LOGE(kTag, "  3) SPLCD 座是否是 2.4 寸屏的座子（丝印 RST/DC/SDA/CS/3V3/SCL），"
                   "不要插着 SPI 屏；");
    ESP_LOGE(kTag, "  4) 模块蓝线=SCL、白线=SDA、红线=VDD、黑线=GND、黄线(ALT)悬空；");
    ESP_LOGE(kTag, "  5) 上下拉：模块背面有 4 颗 4R7，接上 3V3 后 SDA/SCL 静态应为约 3.3V。");
}

void sampleTask(void*) {
    vTaskDelay(pdMS_TO_TICKS(kStartDelayMs));

    /* 现场插线不用重烧固件：初始化失败就一直重试 */
    while (g_bus.begin(kSdaGpio, kSclGpio, kBusHz) != ESP_OK) {
        ESP_LOGE(kTag, "软件 I2C 初始化失败（SDA=%d SCL=%d），%u ms 后重试",
                 static_cast<int>(kSdaGpio), static_cast<int>(kSclGpio),
                 static_cast<unsigned>(kRetryMs));
        vTaskDelay(pdMS_TO_TICKS(kRetryMs));
    }

    hb::Tmp117 sensor(g_bus, kAddr);
    while (!sensor.begin()) {
        printWiringHint();
        vTaskDelay(pdMS_TO_TICKS(kRetryMs));
    }

    /* 丢弃上电后的第一份读数（寄存器刚填值） */
    hb::Tmp117::Sample warmup{};
    sensor.read(warmup);
    vTaskDelay(pdMS_TO_TICKS(50));

    ESP_LOGI(kTag, "开始采样：地址 0x%02X（SDA=%d SCL=%d 软件 I2C），%u ms 一次，界面约 1 s 刷新",
             kAddr, static_cast<int>(kSdaGpio), static_cast<int>(kSclGpio),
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
    /* 优先级 2、栈 4 KB、绑 core 1：与 docs/architecture.md 里 temp_task 的规划一致 */
    xTaskCreatePinnedToCore(sampleTask, "temp_sample", 4096, nullptr, 2, nullptr, 1);
}