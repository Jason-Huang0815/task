#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "app/app_controller.h"
#include "common/version.h"
#include "service/event_bus.h"

// 在 bringup_i2c.cpp / imu_sample.cpp 里实现（C 链接，避免 C++ 名字修饰）
extern "C" void hb_bringup_i2c_mpu(void);
extern "C" void hb_start_imu_sampling(void);

extern "C" void app_main(void) {
    static const char* kTag = "main";

    hb::EventBus bus;
    hb::AppController app(bus);

    if (!app.begin()) {
        ESP_LOGE(kTag, "init failed");
    }

    // P1 自检：I2C 总线 + MPU6050（接好线后开机跑一次，验证接线与通信）
    hb_bringup_i2c_mpu();

    // 50 Hz 连续采样，CSV 输出（等 3 秒、采 20 秒后自动停）
    hb_start_imu_sampling();

    // BRING-UP 心跳：原生 USB 口复位后会重新枚举，启动瞬间那一行日志收不到，
    // 所以每秒再打一行，用来确认固件真的在跑。接口冻结（P1）后可删掉。
    uint32_t tick = 0;
    while (true) {
        app.tick();
        ESP_LOGI(kTag, "alive #%" PRIu32 ", v%s, up %" PRId64 " ms", ++tick, hb::version(),
                 esp_timer_get_time() / 1000);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
