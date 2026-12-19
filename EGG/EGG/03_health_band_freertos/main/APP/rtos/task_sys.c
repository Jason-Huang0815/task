/**
 ****************************************************************************************************
 * @file        task_sys.c
 * @brief       系统服务任务(核 0): 时钟 / 久坐状态机 / 测量流程 / 命令处理
 ****************************************************************************************************
 * @attention
 *
 *  这是核 0 上的"业务主循环", 同时承担两件事:
 *
 *  1. 1 Hz 周期业务
 *       - 时钟走字(app_data_clock_tick)
 *       - 心率血氧测量倒计时(界面点按钮 → 命令队列 → 这里推进)
 *       - 久坐状态机(根据步数变化判断"在走"还是"坐着", 到阈值发提醒)
 *       - 定时同步(到点用任务通知叫醒 comm 任务)
 *
 *  2. 事件驱动命令
 *       - 用 xQueueReceive(…, 200ms) 同时兼作"睡眠": 有命令立刻处理,
 *         没命令就等 200 ms, 5 次凑满 1 s 再跑一次周期业务。
 *         这样一个任务既不用忙等, 也不用额外定时器。
 *
 ****************************************************************************************************
 */

#include "app_tasks.h"

#include "esp_log.h"

#include "app_data.h"
#include "app_ipc.h"

#define TAG                 "task_sys"

#define LOOP_MS             200         /* 命令轮询/睡眠节拍 */
#define LOOPS_PER_SEC       (1000 / LOOP_MS)

/* 久坐状态机 */
#define SIT_MIN_PER_TICK    1           /* 每 1 s 累加 1 分钟(演示加速; 真实产品改为按真实分钟计) */
#define STAND_RESET_SEC     20          /* 连续 20 s 没有动作才算"坐下", 防止误判 */
#define SYNC_DEFAULT_SEC    30          /* 首次同步在 30 s 后 */

static uint32_t s_sit_min      = 30;    /* 内部久坐分钟数 */
static bool     s_sitting      = true;  /* 内部"是否坐着" */
static uint32_t s_stand_sec    = 0;     /* 站立计时 */
static bool     s_sit_alerted  = false; /* 本轮久坐是否已提醒过 */
static uint32_t s_sync_left_s  = SYNC_DEFAULT_SEC;
static uint32_t s_last_steps   = 0;
static uint32_t s_loop_cnt     = 0;

/**
 * @brief   一次测量结束: 按信号质量判定成功/失败, 并通知界面
 */
static void measure_finish(void)
{
    app_data_t d;

    app_data_snapshot(&d);

    uint8_t state = (d.hr_quality >= 50) ? APP_HR_STATE_OK : APP_HR_STATE_FAIL;

    app_data_set_hr_state(state);

    ESP_LOGI(TAG, "测量结束: %s  bpm=%u  spo2=%u  质量=%u",
             (state == APP_HR_STATE_OK) ? "成功" : "信号弱",
             (unsigned)d.hr_bpm, (unsigned)d.spo2, (unsigned)d.hr_quality);

    app_evt_set(APP_EVT_HR_DONE);
}

/**
 * @brief   久坐状态机(1 Hz)
 * @note    用"步数是否变化"判断有没有在走:
 *            有变化 → 判定在活动, 久坐清零;
 *            没变化 → 连续 STAND_RESET_SEC 秒后判定为坐下, 开始累计久坐分钟;
 *          到达阈值 → 置提醒标志 + 置事件位(界面立刻弹窗)。
 */
static void sedentary_tick(void)
{
    app_data_t d;

    app_data_snapshot(&d);

    bool moving = (d.steps != s_last_steps);

    s_last_steps = d.steps;

    /* 界面可能改过久坐状态("立即起身"/"稍后提醒"), 以数据层为准同步一次 */
    if (d.sit_minutes != s_sit_min)
    {
        s_sit_min = d.sit_minutes;
    }

    if (moving)
    {
        s_sit_min   = 0;
        s_sitting   = false;
        s_stand_sec = 0;
    }
    else if (!s_sitting)
    {
        if (++s_stand_sec >= STAND_RESET_SEC)
        {
            s_sitting   = true;
            s_sit_min   = 0;
        }
    }
    else
    {
        s_sit_min += SIT_MIN_PER_TICK;
    }

    app_data_set_sit((uint16_t)s_sit_min, s_sitting);

    if (s_sitting && (s_sit_min >= d.sit_threshold))
    {
        if (!s_sit_alerted)
        {
            s_sit_alerted = true;

            app_data_sit_alert_raise();
            app_evt_set(APP_EVT_SIT_ALERT);

            ESP_LOGW(TAG, "久坐提醒: 已坐 %u 分钟(阈值 %u)", (unsigned)s_sit_min, (unsigned)d.sit_threshold);
        }
    }
    else
    {
        s_sit_alerted = false;
    }
}

/**
 * @brief   1 秒周期业务
 */
static void tick_1s(void)
{
    /* 1. 时钟 */
    app_data_clock_tick();

    /* 2. 心率血氧测量倒计时 */
    if (app_data_hr_measuring())
    {
        if (app_data_hr_measure_step())
        {
            measure_finish();
        }
    }

    /* 3. 久坐 */
    sedentary_tick();

    /* 4. 定时同步: 到点用任务通知叫醒 comm 任务 */
    if (s_sync_left_s > 0)
    {
        s_sync_left_s--;
    }

    if (s_sync_left_s == 0)
    {
        app_data_t d;

        app_data_snapshot(&d);

        s_sync_left_s = (uint32_t)d.sync_interval_min * 60u;
        if (s_sync_left_s < 10) s_sync_left_s = 10;

        app_comm_notify();
    }
}

/**
 * @brief   处理一条来自界面(核 1)的命令
 */
static void handle_cmd(const app_cmd_t *cmd)
{
    switch (cmd->id)
    {
        case APP_CMD_HR_START:
            app_data_request_hr_measure();
            ESP_LOGI(TAG, "收到命令: 开始测量(core%d → core%d)",
                     APP_CORE_UI, APP_CORE_ACQ);
            break;

        case APP_CMD_HR_CANCEL:
            app_data_cancel_hr_measure();
            ESP_LOGI(TAG, "收到命令: 取消测量");
            break;

        case APP_CMD_SYNC_NOW:
            app_comm_notify();
            ESP_LOGI(TAG, "收到命令: 立即同步");
            break;

        default:
            ESP_LOGW(TAG, "未知命令 %d", (int)cmd->id);
            break;
    }
}

void task_sys(void *arg)
{
    (void)arg;

    app_data_t d;

    app_data_snapshot(&d);
    s_last_steps = d.steps;
    s_sit_min    = d.sit_minutes;
    s_sitting    = d.sitting;

    ESP_LOGI(TAG, "启动: core=%d prio=%u, 久坐 %u 分钟/阈值 %u 分钟",
             xPortGetCoreID(), (unsigned)uxTaskPriorityGet(NULL),
             (unsigned)s_sit_min, (unsigned)d.sit_threshold);

    for (;;)
    {
        app_cmd_t cmd;

        if (app_cmd_fetch(&cmd, pdMS_TO_TICKS(LOOP_MS)) == pdTRUE)
        {
            handle_cmd(&cmd);
        }

        if (++s_loop_cnt >= LOOPS_PER_SEC)
        {
            s_loop_cnt = 0;
            tick_1s();
        }
    }
}
