#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "common/version.h"

// 屏幕 + 界面装配（ui_port.cpp）
extern "C" void hb_ui_start(void);

extern "C" void app_main(void) {
    ESP_LOGI("main", "固件启动 v%s", hb::version());

    // 装配 RGB 屏、触摸与界面。此函数内部是常驻循环，不返回。
    hb_ui_start();

    // 理论上到不了这里；保留兜底，避免看门狗复位。
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}