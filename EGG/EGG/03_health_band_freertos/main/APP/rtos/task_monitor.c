/**
 ****************************************************************************************************
 * @file        task_monitor.c
 * @brief       双核运行状态监控任务(核 0, 最低优先级)
 ****************************************************************************************************
 * @attention
 *
 *  每 10 s 打印一次"双核任务表", 用于验证双核确实在并行工作, 也是调优依据:
 *
 *      CORE  TASK          STATE PRIO  STACK_FREE   CPU%
 *       0    sensor        B      5     2984         3.1
 *       1    ui            R      6     6120        38.4
 *      ...
 *      CPU: core0 12.3%  core1 41.7%
 *
 *  数据来源:
 *      - uxTaskGetSystemState()  : 每个任务的优先级/状态/栈水位/运行时间
 *      - TaskStatus_t.xCoreID    : 任务绑定在哪个核(需要 configUSE_TRACE_FACILITY)
 *      - 运行时间统计             : 需要 CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS,
 *                                  本工程用 ESP TIMER(1 MHz) 作为统计时钟
 *
 *  注意: CPU% 是"占某个核的比例", 每个核的所有任务(含 IDLE)加起来约 100%。
 *        监控任务本身优先级最低, 只在其他任务都阻塞时才跑, 对系统几乎没有影响。
 *
 ****************************************************************************************************
 */

#include "app_tasks.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "app_ipc.h"

#define TAG             "rtos_mon"
#define PERIOD_MS       10000           /* 10 s 打印一次 */
#define MAX_TASKS       24

#if CONFIG_FREERTOS_USE_TRACE_FACILITY

typedef struct
{
    TaskHandle_t handle;                /* 任务句柄 */
    uint32_t     run_time;              /* 上一次采到的运行时间(µs) */
} prev_entry_t;

static prev_entry_t s_prev[MAX_TASKS];
static UBaseType_t  s_prev_n  = 0;
static int64_t      s_last_us = 0;

/**
 * @brief   任务状态 -> 单字符
 */
static char state_char(eTaskState st)
{
    switch (st)
    {
        case eRunning:   return 'R';    /* 正在运行 */
        case eReady:     return 'r';    /* 就绪, 等待调度 */
        case eBlocked:   return 'B';    /* 阻塞(等队列/延时) */
        case eSuspended: return 'S';    /* 挂起 */
        case eDeleted:   return 'D';    /* 已删除 */
        default:         return '?';
    }
}

/**
 * @brief   在上一轮记录里查某个任务的运行时间
 */
static uint32_t prev_lookup(TaskHandle_t h)
{
    for (UBaseType_t i = 0; i < s_prev_n; i++)
    {
        if (s_prev[i].handle == h)
        {
            return s_prev[i].run_time;
        }
    }

    return 0;
}

/**
 * @brief   打印一次双核任务表
 */
static void monitor_dump(void)
{
    static TaskStatus_t st[MAX_TASKS];
    uint32_t            total_rt = 0;
    UBaseType_t         n;
    int64_t             now_us = esp_timer_get_time();
    uint32_t            window_us;
    uint32_t            cpu_x10[3] = {0, 0, 0};     /* 0 核 / 1 核 / 未绑定 */
    uint16_t            q_cmd, q_motion, q_ppg, q_temp;

    window_us = (s_last_us == 0) ? (uint32_t)PERIOD_MS * 1000u : (uint32_t)(now_us - s_last_us);
    if (window_us == 0) window_us = 1;
    s_last_us = now_us;

    n = uxTaskGetSystemState(st, MAX_TASKS, &total_rt);

    ESP_LOGI(TAG, "================ 双核任务表 (统计窗口 %u ms) ================", (unsigned)(window_us / 1000));
    ESP_LOGI(TAG, "CORE  TASK             STATE PRIO  STACK_FREE   CPU%%");

    for (UBaseType_t i = 0; i < n; i++)
    {
        uint32_t delta = st[i].ulRunTimeCounter - prev_lookup(st[i].xHandle);
        /* 该任务占用"单核"的百分比 ×10(整数运算, 避免浮点开销) */
        uint32_t cpu_x10_task = (uint32_t)((uint64_t)delta * 1000u / (uint64_t)window_us);

        int core = (int)st[i].xCoreID;

        if (core >= 0 && core < 2)
        {
            cpu_x10[core] += cpu_x10_task;
        }
        else
        {
            cpu_x10[2] += cpu_x10_task;
            core = -1;
        }

        ESP_LOGI(TAG, "%4d  %-16s %c     %2u    %6u B   %3u.%u",
                 core, st[i].pcTaskName, state_char(st[i].eCurrentState),
                 (unsigned)st[i].uxCurrentPriority,
                 (unsigned)st[i].usStackHighWaterMark,
                 (unsigned)(cpu_x10_task / 10u), (unsigned)(cpu_x10_task % 10u));
    }

    ESP_LOGI(TAG, "CPU 合计: core0 %u.%u%%  core1 %u.%u%%  (单核 100%% 为满, 含 IDLE 任务)",
             (unsigned)(cpu_x10[0] / 10u), (unsigned)(cpu_x10[0] % 10u),
             (unsigned)(cpu_x10[1] / 10u), (unsigned)(cpu_x10[1] % 10u));

    app_ipc_stats(&q_cmd, &q_motion, &q_ppg, &q_temp);

    ESP_LOGI(TAG, "队列积压: cmd=%u/%u  acc=%u/16  ppg=%u/64  temp=%u/4",
             (unsigned)q_cmd, 8u, (unsigned)q_motion, (unsigned)q_ppg, (unsigned)q_temp);

    ESP_LOGI(TAG, "内存: 内部剩余 %u B(最低 %u B), PSRAM 剩余 %u B, 任务数 %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)uxTaskGetNumberOfTasks());

    /* 本轮快照存起来, 供下一次算差值 */
    s_prev_n = (n > MAX_TASKS) ? MAX_TASKS : n;

    for (UBaseType_t i = 0; i < s_prev_n; i++)
    {
        s_prev[i].handle   = st[i].xHandle;
        s_prev[i].run_time = st[i].ulRunTimeCounter;
    }
}

#endif /* CONFIG_FREERTOS_USE_TRACE_FACILITY */

void task_monitor(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "启动: core=%d prio=%u, 每 %d ms 打印一次双核任务表",
             xPortGetCoreID(), (unsigned)uxTaskPriorityGet(NULL), PERIOD_MS);

    for (;;)
    {
        vTaskDelay(pdMS_TO_TICKS(PERIOD_MS));

#if CONFIG_FREERTOS_USE_TRACE_FACILITY
        monitor_dump();
#else
        ESP_LOGW(TAG, "未开启 configUSE_TRACE_FACILITY, 无法统计任务运行时间");
#endif
    }
}
