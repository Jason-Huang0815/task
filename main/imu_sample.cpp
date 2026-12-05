/**
 * @file    imu_sample.cpp
 * @brief   50 Hz 连续采样 MPU6050，边采边算步数
 *
 * 输出格式（每行一个样本，单位：g 和 deg/s）：
 *   imu:  t_ms,ax,ay,az,gx,gy,gz      ← 原始数据，便于存文件后离线分析
 *   step: steps=N cadence=M           ← 每确认一步打印一行
 *
 * 计步在板子上完成（hb::StepDetector），不依赖电脑。
 * 开机恢复上次保存的累计步数，再校准传感器并继续累计。
 */

#include <atomic>
#include <cinttypes>
#include <cstdint>

#include "driver/mpu6050.h"
#include "driver/step_detector.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/i2c_bus.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace {

const char* kTag = "imu";
std::atomic<uint32_t> g_step_count{0};

constexpr char kCheckpointTag[] = "step_store";
constexpr char kStepNamespace[] = "hb_steps";
constexpr char kStepKey[] = "count";
constexpr TickType_t kCheckpointInterval = pdMS_TO_TICKS(60000);

struct StepCheckpoint {
    nvs_handle_t handle;
    uint32_t savedSteps;
};

StepCheckpoint g_step_checkpoint{};

constexpr uint8_t kAddr = 0x68;
constexpr uint32_t kPeriodMs = 20;    /* 50 Hz 采样周期 */
constexpr uint32_t kStartDelayMs = 3000;
constexpr uint32_t kSamples = 50 * 30; /* 30 秒（留足走动演示的时间） */

void checkpointTask(void* context) {
    auto& checkpoint = *static_cast<StepCheckpoint*>(context);
    TickType_t lastWake = xTaskGetTickCount();
    while (true) {
        vTaskDelayUntil(&lastWake, kCheckpointInterval);
        const uint32_t steps = g_step_count.load(std::memory_order_relaxed);
        if (steps == checkpoint.savedSteps) {
            continue;
        }
        esp_err_t err = nvs_set_u32(checkpoint.handle, kStepKey, steps);
        if (err == ESP_OK) {
            err = nvs_commit(checkpoint.handle);
        }
        if (err != ESP_OK) {
            ESP_LOGE(kCheckpointTag, "保存步数失败: %s", esp_err_to_name(err));
            continue;
        }
        checkpoint.savedSteps = steps;
        ESP_LOGI(kCheckpointTag, "已保存累计步数: %" PRIu32, steps);
    }
}

void startStepCheckpoint() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_OK) {
        err = nvs_open(kStepNamespace, NVS_READWRITE, &g_step_checkpoint.handle);
    }
    if (err != ESP_OK) {
        ESP_LOGE(kCheckpointTag, "无法打开步数存储: %s", esp_err_to_name(err));
        return;
    }

    uint32_t savedSteps = 0;
    err = nvs_get_u32(g_step_checkpoint.handle, kStepKey, &savedSteps);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGE(kCheckpointTag, "读取步数失败: %s", esp_err_to_name(err));
        nvs_close(g_step_checkpoint.handle);
        return;
    }

    g_step_checkpoint.savedSteps = savedSteps;
    g_step_count.store(savedSteps, std::memory_order_relaxed);
    ESP_LOGI(kCheckpointTag, "开机累计步数: %" PRIu32, savedSteps);
    if (xTaskCreate(checkpointTask, "step_store", 3072, &g_step_checkpoint, 1, nullptr) != pdPASS) {
        ESP_LOGE(kCheckpointTag, "无法启动步数保存任务");
        nvs_close(g_step_checkpoint.handle);
    }
}

void sampleTask(void*) {
    const uint32_t restoredSteps = g_step_count.load(std::memory_order_relaxed);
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

    ESP_LOGI(kTag, "START 50Hz (连续采样 + 板载计步)");
    ESP_LOGI(kTag, "t_ms,ax,ay,az,gx,gy,gz");

    /* 板载计步器：参数即 5×100 步标定的那套（见 StepParams 默认值） */
    hb::StepDetector steps;

    const int64_t t0 = esp_timer_get_time();
    TickType_t lastWake = xTaskGetTickCount();

    /* 连续采样：不再限定样本数，随时读串口都有数据 */
    for (uint32_t i = 0;; ++i) {
        hb::ImuFrame f{};
        if (imu.read(f)) {
            const int64_t nowUs = esp_timer_get_time();
            ESP_LOGI(kTag, "%lld,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f",
                     static_cast<long long>((nowUs - t0) / 1000), f.ax, f.ay, f.az,
                     f.gx, f.gy, f.gz);

            const float tSec = static_cast<float>(nowUs - t0) * 1e-6f;
            if (steps.update(tSec, f.ax, f.ay, f.az)) {
                const uint32_t sessionSteps = static_cast<uint32_t>(steps.steps());
                const uint32_t count = sessionSteps > UINT32_MAX - restoredSteps
                                           ? UINT32_MAX
                                           : restoredSteps + sessionSteps;
                g_step_count.store(count, std::memory_order_relaxed);
                ESP_LOGI("step", "steps=%" PRIu32 " cadence=%.0f", count, steps.cadence());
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
    startStepCheckpoint();
    xTaskCreate(sampleTask, "imu_sample", 4096, nullptr, 5, nullptr);
}
