/**
 * @file    imu_sample.cpp
 * @brief   50 Hz 连续采样 MPU6050，按 CSV 格式输出，便于存文件后分析
 *
 * 输出格式（每行一个样本，单位：g 和 deg/s）：
 *   imu: t_ms,ax,ay,az,gx,gy,gz
 *
 * 用法：开机后等 3 秒开始，采 20 秒自动停止。想重新采就按板子上的 RST。
 *   3 秒延迟是给原生 USB 口留出重新枚举的时间，否则日志开头会丢。
 */

#include <cstdint>

#include "driver/mpu6050.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/i2c_bus.h"

namespace {

const char* kTag = "imu";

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

    ESP_LOGI(kTag, "START 50Hz (连续采样，不再停止)");
    ESP_LOGI(kTag, "t_ms,ax,ay,az,gx,gy,gz");

    const int64_t t0 = esp_timer_get_time();
    TickType_t lastWake = xTaskGetTickCount();

    /* 连续采样：不再限定样本数，随时读串口都有数据 */
    for (uint32_t i = 0;; ++i) {
        hb::ImuFrame f{};
        if (imu.read(f)) {
            ESP_LOGI(kTag, "%lld,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f",
                     static_cast<long long>((esp_timer_get_time() - t0) / 1000), f.ax, f.ay, f.az,
                     f.gx, f.gy, f.gz);
        }
        /* vTaskDelayUntil：严格 20 ms 周期，不会被读 I2C 的耗时拖慢 */
        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(kPeriodMs));
    }
}

}  // namespace

extern "C" void hb_start_imu_sampling(void) {
    xTaskCreate(sampleTask, "imu_sample", 4096, nullptr, 5, nullptr);
}