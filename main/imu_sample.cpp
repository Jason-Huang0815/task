/**
 * @file    imu_sample.cpp
 * @brief   50 Hz 连续采样 MPU6050，边采边算步数
 *
 * 输出格式：
 *   step: steps=N cadence=M           ← 每确认一步打印一行
 *   imu:  t_ms,ax,ay,az,gx,gy,gz      ← 仅当 CONFIG_HB_IMU_TRACE_SAMPLES=y 时逐样本打印
 *          （menuconfig → Health Band → IMU trace；默认关闭，50Hz 串口日志会占 UI 核时间）
 *
 * 计步在板子上完成（hb::StepDetector），不依赖电脑。
 * 采样任务固定在 core 1、低优先级 1：不与固定在 core 0 的 UI/LVGL 抢 CPU。
 * 用法：开机后等 3 秒开始；按 RST 重新校准并清零步数。
 */

#include <atomic>
#include <cstdint>

#include "driver/mpu6050.h"
#include "driver/step_detector.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/i2c_bus.h"
#include "sdkconfig.h"

extern "C" bool hb_bsp_motor_is_active(void);

namespace {

const char* kTag = "imu";
std::atomic<uint32_t> g_step_count{0};

constexpr uint8_t kAddr = 0x68;
constexpr uint32_t kPeriodMs = 20;    /* 50 Hz 采样周期 */
constexpr uint32_t kStartDelayMs = 3000;
constexpr uint32_t kSamples = 50 * 30; /* 30 秒（留足走动演示的时间） */

void sampleTask(void*) {
    /* 等原生 USB 口重新枚举完成 */
    vTaskDelay(pdMS_TO_TICKS(kStartDelayMs));

    auto& bus = hb::I2CBus::instance();
    hb::Mpu6050 imu(bus, kAddr);
    if (!imu.begin()) {
        ESP_LOGE(kTag, "MPU6050 begin failed, sampling aborted");
        vTaskDelete(nullptr);
        return;
    }

    /* 丢弃上电后的第一帧（寄存器还没填有效值） */
    hb::ImuFrame warmup{};
    imu.read(warmup);
    vTaskDelay(pdMS_TO_TICKS(20));

    /* 静态零偏校准：100 帧 × 20 ms = 2 秒，期间板子必须静止平放 */
    ESP_LOGI(kTag, "开始静态校准，请保持板子静止平放 2 秒...");
    if (!imu.calibrate()) {
        ESP_LOGW(kTag, "校准失败，使用原始数据（零偏未扣除）");
    }

    ESP_LOGI(kTag, "START 50Hz (连续采样 + 板载计步) core=%d prio=%u", xPortGetCoreID(),
             (unsigned)uxTaskPriorityGet(nullptr));
#if CONFIG_HB_IMU_TRACE_SAMPLES
    ESP_LOGI(kTag, "原始样本日志: 开 (50Hz 串口输出)");
    ESP_LOGI(kTag, "t_ms,ax,ay,az,gx,gy,gz");
#else
    ESP_LOGI(kTag, "原始样本日志: 关 (仅输出 START 与逐步日志)");
#endif

    /* 板载计步器：参数即 5×100 步标定的那套（见 StepParams 默认值） */
    hb::StepParams stepParams;
    stepParams.muteSec = 0.30f;  // 震动期间及停振后 300 ms，不让马达把自己震成一步
    hb::StepDetector steps(stepParams);

    const int64_t t0 = esp_timer_get_time();
    TickType_t lastWake = xTaskGetTickCount();

    /* 连续采样：不再限定样本数，随时读串口都有数据 */
    for (uint32_t i = 0;; ++i) {
        hb::ImuFrame f{};
        if (imu.read(f)) {
            const int64_t nowUs = esp_timer_get_time();
#if CONFIG_HB_IMU_TRACE_SAMPLES
            ESP_LOGI(kTag, "%lld,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f",
                     static_cast<long long>((nowUs - t0) / 1000), f.ax, f.ay, f.az,
                     f.gx, f.gy, f.gz);
#endif

            const float tSec = static_cast<float>(nowUs - t0) * 1e-6f;
            if (hb_bsp_motor_is_active()) {
                steps.muteFrom(tSec);
            }
            if (steps.update(tSec, f.ax, f.ay, f.az)) {
                const int count = steps.steps();
                g_step_count.store(static_cast<uint32_t>(count), std::memory_order_relaxed);
                ESP_LOGI("step", "steps=%d cadence=%.0f", count, steps.cadence());
            }
        }
        /* vTaskDelayUntil：严格 20 ms 周期，不会被读 I2C 的耗时拖慢 */
        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(kPeriodMs));
    }
}

}  // namespace

extern "C" uint32_t hb_imu_steps(void) {
    return g_step_count.load(std::memory_order_relaxed);
}

extern "C" void hb_start_imu_sampling(void) {
    /* 栈 8192：打开逐样本浮点日志时 newlib 的 vsnprintf 是栈大户，4096 字节
       在真机上直接 stack overflow（实测崩过一次）；关日志后也先保留该余量。
       固定 core 1、低优先级 1：不与固定在 core 0 的 UI/LVGL 抢 CPU。 */
    xTaskCreatePinnedToCore(sampleTask, "imu_sample", 8192, nullptr, 1, nullptr, 1);
}
