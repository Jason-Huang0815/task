/**
 ****************************************************************************************************
 * @file        task_ui.c
 * @brief       界面任务(核 0, 与 RGB 屏中断同核)
 ****************************************************************************************************
 * @attention
 *
 *  LVGL 不是线程安全的: 所有 lv_xxx() 调用必须来自同一个任务。
 *  本工程把整个界面放在核 0 的 ui 任务里, 核 1 的采集/算法任务绝不碰 LVGL。
 *
 *  为什么是核 0 而不是核 1:
 *      RGB 屏的 DMA/EOF 中断是在 app_main(核 0) 上创建的, 界面 flush 直接写那块
 *      PSRAM 帧缓冲。只有"写"和"读"同核, 才满足 DCache 一致、时基一致、
 *      帧缓冲切换有序 —— 这三条任意一条跨核都会让屏幕撕裂或闪烁。
 *      采集/算法放核 1, 两边依然是并行工作。
 *
 *  循环结构:
 *      lvgl_port_tick_update() 在本地推进时基(与 lv_timer_handler 同核),
 *      lv_timer_handler() 返回"距离下一个 LVGL 定时器还有多少毫秒",
 *      就按这个时长去等事件组; 一旦采集核置位(数据变更/久坐提醒/测量完成),
 *      立刻被唤醒处理, 不用轮询。
 *
 ****************************************************************************************************
 */

#include "app_tasks.h"

#include "esp_log.h"

#include "app_data.h"
#include "app_ipc.h"
#include "lvgl_port.h"
#include "ui_app.h"

#define TAG             "task_ui"
#define UI_WAIT_MAX_MS  20              /* 最长睡 20 ms, 保证触摸/动画响应 */

void task_ui(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "启动: core=%d prio=%u, 与 RGB 屏中断同核",
             xPortGetCoreID(), (unsigned)uxTaskPriorityGet(NULL));

    /* 界面(所有 LVGL 对象的创建)必须在本任务里完成 */
    ui_app_start();

    for (;;)
    {
        /* 1. 先在界面核本地推进 LVGL 时基。
         *    不用 esp_timer 回调: esp_timer 的 Timer 任务固定在核 0, 而 sys_time 是普通
         *    静态变量, 两个核的 L1 DCache 互不可见。界面一旦不在核 0, 跨核写就会让界面
         *    读到旧值, 定时器时走时停, 画面持续跳动。
         *    放在本任务里推进, 界面绑哪个核都对。
         */
        lvgl_port_tick_update();

        /* 2. 让 LVGL 处理定时器/动画/输入, 顺便问它下次什么时候需要被唤醒 */
        uint32_t next_ms = lv_timer_handler();

        if (next_ms == 0)          next_ms = 1;
        if (next_ms > UI_WAIT_MAX_MS) next_ms = UI_WAIT_MAX_MS;

        /* 3. 睡到"LVGL 该干活"或"业务核有事件", 谁先到算谁 */
        EventBits_t bits = app_evt_wait(APP_EVT_ALL, pdMS_TO_TICKS(next_ms));

        /* 4. 处理跨核事件 */
        if (bits & APP_EVT_SIT_ALERT)
        {
            ui_app_on_sit_alert();      /* 久坐到达阈值: 立刻弹窗, 不等 200 ms 刷新周期 */
        }

        if (bits & APP_EVT_HR_DONE)
        {
            app_data_t d;

            app_data_snapshot(&d);

            ESP_LOGI(TAG, "[core%d] 收到测量完成事件: bpm=%u spo2=%u 质量=%u",
                     xPortGetCoreID(), (unsigned)d.hr_bpm,
                     (unsigned)d.spo2, (unsigned)d.hr_quality);
        }
    }
}
