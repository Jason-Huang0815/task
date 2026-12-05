/**
 * @file    temp_sample.cpp
 * @brief   温度传感器 TMP117 的采样任务：1 Hz 出数，交给界面层显示。
 *
 * 接线（当前实物，与 MPU6050 / GT9xxx 触摸共用一条总线）：
 *   TMP117 VDD → 3V3          TMP117 GND → GND
 *   TMP117 SCL → GPIO38       TMP117 SDA → GPIO39
 *   TMP117 ADD0 → GND（地址 0x48）    ALT 悬空
 *
 * ★ 不要照样例工程接到 P1 排针的 IO6/IO7 ★
 *   那两个脚在本固件里是 RGB 屏的数据线 B7/B6（见 hb_bsp/RGBLCD/rgblcd.h），
 *   插着屏就没法给传感器用。并到 38/39 还额外省下了上拉电阻——那条总线上的
 *   触摸和 MPU6050 本来就在跑，上拉是现成的。
 *
 * 验证顺序（哪一步断了日志会直接指出）：
 *   1) 总线扫描能看到 0x48（bringup_i2c.cpp 里的 bus.scan()）；
 *   2) 读 Device_ID(0x0F)，低 12 位应为 0x0117；
 *   3) 软复位 → 等 EEPROM_BUSY → 写配置 0x0020（连续转换，15.5 ms × 8 ≈ 124 ms）→ 回读校验；
 *   4) 每 200 ms 读一次，服务层 5 点平均 ≈ 1 s 更新一次屏幕；
 *   5) 屏幕：表盘"体温"卡片与体温页的大数字。
 */

#include <atomic>
#include <cstdint>

#include "driver/tmp117.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/i2c_bus.h"
#include "service/temp_service.h"

namespace {

const char* kTag = "temp";

constexpr uint8_t kAddr = 0x48;           /* ADD0 接地 */
constexpr uint32_t kStartDelayMs = 3000;  /* 等原生 USB 重新枚举、触摸总线建好 */
constexpr uint32_t kPeriodMs = 200;       /* 5 Hz 采样，服务层 5 点平均约 1 s */
constexpr uint32_t kRetryMs = 2000;       /* 初始化失败的重试间隔 */
constexpr int64_t kLogEveryMs = 5000;     /* 正常运行时的日志节流 */

/* 界面线程只读这两个原子量，绝不碰 I2C */
std::atomic<int32_t> g_tempX100{0};
std::atomic<bool> g_valid{false};

/* 只由采样任务访问，不需要加锁 */
hb::TempService g_service;

void printWiringHint() {
    ESP_LOGE(kTag, "TMP117(0x%02X) 初始化失败，%u ms 后重试。先查：", kAddr,
             static_cast<unsigned>(kRetryMs));
    ESP_LOGE(kTag, "  1) VDD 是否接 3.3V（接 5V 会烧 IO），GND 是否共地；");
    ESP_LOGE(kTag, "  2) SCL 是否接 GPIO38、SDA 是否接 GPIO39（与 MPU6050 同一对线，不要接反）；");
    ESP_LOGE(kTag, "  3) ADD0 是否接地（地址 0x48；接 VDD 是 0x49，本任务只找 0x48）；");
    ESP_LOGE(kTag, "  4) 往上翻串口日志，看 I2C 扫描里有没有 0x48。");
}

void sampleTask(void*) {
    vTaskDelay(pdMS_TO_TICKS(kStartDelayMs));

    auto& bus = hb::I2CBus::instance();
    hb::Tmp117 sensor(bus, kAddr);

    /* 插上就能跑：初始化失败不退出任务，每 2 秒重试一次，现场插线不用重新烧固件 */
    while (!sensor.begin()) {
        printWiringHint();
        vTaskDelay(pdMS_TO_TICKS(kRetryMs));
    }

    /* 丢弃上电后的第一份读数（寄存器刚填值） */
    hb::Tmp117::Sample warmup{};
    sensor.read(warmup);
    vTaskDelay(pdMS_TO_TICKS(50));

    ESP_LOGI(kTag, "开始采样：地址 0x%02X，%u ms 一次，界面约 1 s 刷新", kAddr,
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