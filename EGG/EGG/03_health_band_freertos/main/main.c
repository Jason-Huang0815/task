/**
 ******************************************************************************
 * @file        main.c
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.0
 * @date        2025-01-01
 * @brief       智能健康手环 · FreeRTOS 双核版 程序入口
 * @license     Copyright (c) 2020-2032, 广州市星翼电子科技有限公司
 ******************************************************************************
 * @attention
 *
 * 实验平台:正点原子 ESP32-S3 开发板 + 4.3 寸 RGB 触摸屏
 *
 * 启动流程(只做三件事, 然后自己退出):
 *
 *      1. nvs_flash_init()   设置项掉电保存用
 *      2. lvgl_port_init()   LCD / 触摸 / LVGL 初始化(此时还没有任何任务, 不存在竞争)
 *      3. app_rtos_start()   建 IPC → 建数据层 → 按表创建 6 个双核任务
 *
 *      之后: 核 0 跑 LVGL 界面(与 RGB 屏中断同核), 核 1 跑 采集/算法/系统服务/通信/监控,
 *            app_main 自己 vTaskDelete(NULL) 让出 8 KB 栈。
 *
 ******************************************************************************
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "nvs_flash.h"

#include "app_rtos.h"
#include "lvgl_port.h"
#include "vib.h"

#define TAG     "app_main"

/**
 * @brief       程序入口
 */
void app_main(void)
{
    esp_err_t ret;

    /* 1. 初始化 NVS(设置项掉电保存会用到) */
    ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());         /* 分区格式不兼容/写满: 擦除重来 */
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    ESP_LOGI(TAG, "启动: core%d, 双核 FreeRTOS 手环工程", xPortGetCoreID());

    /* 2. 振动马达(LEDC PWM): 必须在界面建起来之前就绪,
     *    否则第一次拖"震动强度"滑块时 vib_pulse() 会因为未初始化而静默失效 */
    ESP_ERROR_CHECK(vib_init());

    /* 上电自检: 全速振 300 ms。
     * 这是一刀切开"软件问题"和"硬件问题"的最快办法 ——
     *   上电就振 → 软件/引脚/驱动电路都是通的, 后面只是强度或时长的事;
     *   上电不振 → 别再改代码了, 去查接线(三极管 E/B/C 顺序、二极管方向、马达是否真接上)。
     * 正式演示时如果不想让它响, 把下面这行注释掉即可。 */
    vib_selftest(300);

    /* 3. 显示/触摸/LVGL 初始化(必须在建任务之前, 只做硬件初始化, 不建界面对象) */
    lvgl_port_init();

    /* 4. 创建双核任务: 界面进核 0(与 RGB 屏中断同核), 采集/算法/系统服务进核 1 */
    app_rtos_start();

    /* 5. app_main 的使命结束, 删除自己 */
    ESP_LOGI(TAG, "app_main 退出, 双核任务接管系统");
    vTaskDelete(NULL);
}
