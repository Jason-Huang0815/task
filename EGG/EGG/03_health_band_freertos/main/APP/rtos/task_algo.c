/**
 ****************************************************************************************************
 * @file        task_algo.c
 * @brief       数据处理算法任务(核 0, 队列驱动)
 ****************************************************************************************************
 * @attention
 *
 *  本任务是"消费者": 阻塞在采样队列上, 一有数据就被唤醒(优先级高于采集任务,
 *  所以每次入队后能立刻抢占采集任务把数据算完, 再回去等)。
 *
 *  算完之后并不急着写数据层 —— 每 500 ms 汇总发布一次, 且只写变化过的字段。
 *  这样界面每秒最多被唤醒几次, 而不是被 100 Hz 的采样频率拖死。
 *
 ****************************************************************************************************
 */

#include "app_tasks.h"

#include "esp_log.h"

#include "algo.h"
#include "app_data.h"
#include "app_ipc.h"

#define TAG             "task_algo"
#define PUBLISH_MS      500             /* 结果发布周期 */
#define PPG_DRAIN_MAX   16              /* 一次循环最多消化多少个 PPG 点 */

void task_algo(void *arg)
{
    (void)arg;

    app_data_t boot;

    /* 以开机时数据层里的步数为基准, 算法只累加"自己数出来的"增量 */
    app_data_snapshot(&boot);
    algo_init(boot.steps);

    TickType_t last_pub = xTaskGetTickCount();

    ESP_LOGI(TAG, "启动: core=%d prio=%u, 基准步数 %u",
             xPortGetCoreID(), (unsigned)uxTaskPriorityGet(NULL), (unsigned)boot.steps);

    for (;;)
    {
        ppg_sample_t    ppg;
        motion_sample_t motion;
        int16_t         temp;
        int             n = 0;

        /* ---- 消化 PPG(100 Hz) ---- */
        while ((n < PPG_DRAIN_MAX) && (app_sample_pop_ppg(&ppg, 0) == pdTRUE))
        {
            algo_feed_ppg(&ppg);
            n++;
        }

        /* ---- 消化加速度(50 Hz) ---- */
        while (app_sample_pop_motion(&motion, 0) == pdTRUE)
        {
            algo_feed_motion(&motion);
        }

        /* ---- 消化体温(1 Hz) ---- */
        while (app_sample_pop_temp(&temp, 0) == pdTRUE)
        {
            algo_feed_temp(temp);
        }

        /* ---- 定期发布结果 ---- */
        TickType_t now = xTaskGetTickCount();

        if ((now - last_pub) >= pdMS_TO_TICKS(PUBLISH_MS))
        {
            algo_publish();
            last_pub = now;
        }
        else if (n == 0)
        {
            /* 没有新数据: 让出 CPU(10 ms 后队列里至少又有 1 个 PPG 点) */
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}
