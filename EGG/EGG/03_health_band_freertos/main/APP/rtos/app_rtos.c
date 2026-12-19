/**
 ****************************************************************************************************
 * @file        app_rtos.c
 * @brief       FreeRTOS 双核任务框架实现
 ****************************************************************************************************
 * @attention
 *
 *  ┌───────────────────────────── 任务分工总表 ─────────────────────────────┐
 *  │ 任务      核心  优先级  栈      驱动方式              职责              │
 *  │ ui         0      6   12 KB   LVGL 定时 + 事件组      界面渲染/触摸        │
 *  │ sensor     1      5    4 KB   10 ms 周期节拍         三路传感器采样      │
 *  │ algo       1      6    4 KB   采样队列(阻塞)         计步/心率/血氧/体温 │
 *  │ sys        1      4    4 KB   命令队列(200 ms 超时)  时钟/久坐/测量/命令 │
 *  │ comm       1      3    4 KB   任务通知(120 s 兜底)   打包上传(模拟 BLE)  │
 *  │ monitor    1      2    4 KB   10 s 周期              双核负载/栈水位      │
 *  └────────────────────────────────────────────────────────────────────────┘
 *
 *  为什么界面在核 0: RGB 屏的 DMA/EOF 中断是在 app_main(核 0) 上创建的,
 *      界面的 flush 直接写那块帧缓冲, 只有读写同核才满足 DCache 一致 / 时基一致 /
 *      帧切换有序这三个条件(详见 app_ipc.h 的说明)。采集侧放核 1, 两边依然并行。
 *
 *  优先级设置原则(单核内):
 *      - 越"实时"的任务优先级越高: 算法(6) > 采集(5) > 系统服务(4) > 通信(3) > 监控(2);
 *      - 算法比采集高一级: 采样点入队后算法能立刻抢占, 队列不会堆积;
 *      - 监控最低: 它只在所有任务都阻塞时才运行, 不干扰业务;
 *      - 界面独占核 0 且优先级 6, 与 RGB 屏中断同核, 渲染不会被采集任务打断。
 *
 *  栈大小: 4 KB 对这几个任务足够(监控任务打印任务表时栈用得最多);
 *          界面任务 12 KB, 因为建界面时有较深的 LVGL 调用链。
 *
 ****************************************************************************************************
 */

#include "app_rtos.h"

#include <stdio.h>

#include "esp_chip_info.h"
#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"

#include "app_data.h"
#include "app_ipc.h"
#include "app_tasks.h"
#include "led.h"

#define TAG     "app_rtos"

/*==============================================================================
 *  任务表: 一处定义, 统一创建
 *============================================================================*/
typedef struct
{
    const char    *name;            /* 任务名(串口监控里显示, 最长 16 字节) */
    TaskFunction_t entry;           /* 入口函数 */
    uint32_t       stack;           /* 栈大小(字节) */
    UBaseType_t    prio;            /* 优先级 */
    BaseType_t     core;            /* 绑定核心 */
    const char    *desc;            /* 说明 */
} task_desc_t;

static const task_desc_t s_tasks[] =
{
    { "sensor",  task_sensor,  4096,  5, APP_CORE_ACQ, "传感器采集 100Hz(MPU6050/MAX30102/TMP117)" },
    { "algo",    task_algo,    4096,  6, APP_CORE_ACQ, "计步/心率/血氧/体温算法" },
    { "sys",     task_sys,     4096,  4, APP_CORE_ACQ, "时钟/久坐状态机/测量流程/命令处理" },
    { "comm",    task_comm,    4096,  3, APP_CORE_ACQ, "数据打包上传(模拟 BLE)" },
    { "monitor", task_monitor, 4096,  2, APP_CORE_ACQ, "双核负载与栈水位监控" },
    { "ui",      task_ui,     12288,  6, APP_CORE_UI,  "LVGL 界面渲染与触摸(与屏中断同核)" },
};

#define TASK_NUM    (sizeof(s_tasks) / sizeof(s_tasks[0]))

/*==============================================================================
 *  LED 心跳: 用 FreeRTOS 软件定时器(回调运行在 Timer Service 任务里)
 *============================================================================*/
static TimerHandle_t s_led_timer = NULL;

static void led_heartbeat_cb(TimerHandle_t timer)
{
    (void)timer;

    LED0_TOGGLE();
}

/**
 * @brief   打印任务分工表
 */
static void print_task_table(void)
{
    ESP_LOGI(TAG, "=============== 双核任务分工 ===============");
    ESP_LOGI(TAG, "CORE  TASK        PRIO   STACK   职责");

    for (size_t i = 0; i < TASK_NUM; i++)
    {
        ESP_LOGI(TAG, "%4d  %-10s  %2u    %5u B  %s",
                 (int)s_tasks[i].core, s_tasks[i].name,
                 (unsigned)s_tasks[i].prio, (unsigned)s_tasks[i].stack,
                 s_tasks[i].desc);
    }

    ESP_LOGI(TAG, "===========================================");
}

/**
 * @brief   启动双核任务框架
 */
void app_rtos_start(void)
{
    esp_chip_info_t chip;

    esp_chip_info(&chip);

    ESP_LOGI(TAG, "芯片: %s, %d 个核心, FreeRTOS %s",
             CONFIG_IDF_TARGET, chip.cores, tskKERNEL_VERSION_NUMBER);

#if (configNUMBER_OF_CORES < 2)
    ESP_LOGW(TAG, "当前工程编译为单核模式(configNUMBER_OF_CORES=%d), 双核任务会被全部挤到核 0",
             configNUMBER_OF_CORES);
#endif

    /* 1. IPC 对象(队列/事件组)必须在任务之前建好 */
    app_ipc_init();

    /* 2. 数据层(建互斥锁 + 默认值) */
    app_data_init();

    /* 3. LED 心跳: 软件定时器, 1 s 翻转一次, 直观显示"系统还活着" */
    led_init();
    s_led_timer = xTimerCreate("led", pdMS_TO_TICKS(1000), pdTRUE, NULL, led_heartbeat_cb);

    if (s_led_timer != NULL)
    {
        xTimerStart(s_led_timer, 0);
    }

    /* 4. 建任务 */
    print_task_table();

    for (size_t i = 0; i < TASK_NUM; i++)
    {
        BaseType_t ret = xTaskCreatePinnedToCore(s_tasks[i].entry,
                                                 s_tasks[i].name,
                                                 s_tasks[i].stack,
                                                 NULL,
                                                 s_tasks[i].prio,
                                                 NULL,
                                                 s_tasks[i].core);

        if (ret != pdPASS)
        {
            ESP_LOGE(TAG, "任务 %s 创建失败(栈 %u B, 内部 RAM 不够?)",
                     s_tasks[i].name, (unsigned)s_tasks[i].stack);
        }
    }

    ESP_LOGI(TAG, "6 个任务已创建, 调度器进入双核运行模式");
}
