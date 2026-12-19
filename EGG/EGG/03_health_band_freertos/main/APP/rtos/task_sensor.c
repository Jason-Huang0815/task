/**
 ****************************************************************************************************
 * @file        task_sensor.c
 * @brief       传感器采集任务(核 0, 100 Hz 基础节拍)
 ****************************************************************************************************
 * @attention
 *
 *  一个任务跑三颗传感器, 用"节拍分频"实现三种采样率:
 *
 *      10 ms 节拍(100 Hz) ──┬─ 每次        : MAX30102 采一个 PPG 点   (100 Hz)
 *                            ├─ 每 2 次     : MPU6050  采一个加速度点 (50 Hz)
 *                            └─ 每 100 次   : TMP117   读一次温度     (1 Hz)
 *
 *  为什么用 vTaskDelayUntil 而不是 vTaskDelay?
 *      前者按"绝对时刻"排程, 处理耗时会自动补偿, 采样周期不会越跑越慢;
 *      后者按"相对延时", 每次循环的执行时间都会累加成周期误差。
 *
 *  采样点通过队列交给算法任务: 队列满时丢弃新样本(而不是阻塞),
 *  保证采集节拍永远不被下游拖慢 —— 这是实时系统里"宁可丢点, 不可失步"的常见取舍。
 *
 ****************************************************************************************************
 */

#include "app_tasks.h"

#include "esp_log.h"

#include "app_ipc.h"
#include "sensor_sim.h"

#define TAG             "task_sensor"
#define TICK_MS         10              /* 基础节拍 10 ms */
#define REPORT_TICKS    6000            /* 每 60 s 打印一次采集统计 */

void task_sensor(void *arg)
{
    (void)arg;

    TickType_t last   = xTaskGetTickCount();
    uint32_t   tick   = 0;
    uint32_t   dropped = 0;

    sensor_sim_init();

    ESP_LOGI(TAG, "启动: core=%d prio=%u, PPG 100Hz / ACC 50Hz / TEMP 1Hz",
             xPortGetCoreID(), (unsigned)uxTaskPriorityGet(NULL));

    for (;;)
    {
        ppg_sample_t ppg;

        /* ---- 100 Hz: PPG ---- */
        sensor_sim_ppg(&ppg);

        if (app_sample_push_ppg(&ppg) != pdTRUE)
        {
            dropped++;
        }

        /* ---- 50 Hz: 加速度 ---- */
        if ((tick & 1u) == 0u)
        {
            motion_sample_t motion;

            sensor_sim_motion(&motion);

            if (app_sample_push_motion(&motion) != pdTRUE)
            {
                dropped++;
            }
        }

        /* ---- 1 Hz: 体温 ---- */
        if ((tick % 100u) == 0u)
        {
            if (app_sample_push_temp(sensor_sim_temp_x10()) != pdTRUE)
            {
                dropped++;
            }
        }

        tick++;

        if ((tick % REPORT_TICKS) == 0u)
        {
            ESP_LOGI(TAG, "已采样 %u 拍(约 %u 分钟), 队列丢弃 %u 点",
                     (unsigned)tick, (unsigned)(tick / REPORT_TICKS), (unsigned)dropped);
        }

        vTaskDelayUntil(&last, pdMS_TO_TICKS(TICK_MS));
    }
}
