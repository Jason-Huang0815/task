/**
 ****************************************************************************************************
 * @file        app_data.c
 * @brief       应用数据层实现: 数据模型、跨核互斥访问、传感器写入接口
 ****************************************************************************************************
 */

#include "app_data.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "app_ipc.h"

/*==============================================================================
 *  内部变量
 *============================================================================*/
static app_data_t       s_data;                 /* 唯一的数据实例 */
static SemaphoreHandle_t s_lock = NULL;         /* 递归互斥锁: 允许嵌套加锁 */
static uint32_t         s_dirty = APP_DIRTY_ALL;/* 数据变更标志 */
static uint16_t         s_meas_left_s = 0;      /* 心率测量剩余秒数 */
static uint8_t          s_sit_notified = 0;    /* 本次久坐是否已经提醒过 */

/*==============================================================================
 *  内部工具
 *============================================================================*/

/**
 * @brief   把设置项恢复为出厂默认值(调用者需已持有锁)
 */
static void data_defaults(void)
{
    s_data.battery           = 100;             /* 课程固定 100%, 不做电量检测 */
    s_data.sync_ok           = true;
    s_data.step_goal         = 8000;
    s_data.brightness        = 80;
    s_data.vib_level         = 60;
    s_data.sit_threshold     = 45;
    s_data.sit_threshold_cfg = 45;
    s_data.wrist_on          = true;
    s_data.sync_interval_min = 5;
    s_data.temp_base_x10     = 362;             /* 基线 36.2 ℃ */
    s_data.temp_x10          = 362;
    s_data.hr_bpm            = 76;
    s_data.hr_quality        = 85;
    s_data.spo2              = 98;
    s_data.hr_state          = APP_HR_STATE_IDLE;
}

/*==============================================================================
 *  生命周期
 *============================================================================*/

/**
 * @brief   初始化数据层
 * @note    在 app_rtos_start() 里、创建任务之前调用一次(核 0)
 */
void app_data_init(void)
{
    if (s_lock == NULL)
    {
        s_lock = xSemaphoreCreateRecursiveMutex();
        configASSERT(s_lock != NULL);
    }

    memset(&s_data, 0, sizeof(s_data));

    /* 开机默认时间(测试用): 2026-10-21 周三 08:30:00 */
    s_data.year    = 2026;
    s_data.month   = 10;
    s_data.day     = 21;
    s_data.weekday = 3;
    s_data.hour    = 8;
    s_data.minute  = 30;
    s_data.second  = 0;

    data_defaults();

    /* 初始状态: 今天已经走了 1240 步, 已坐 30 分钟(阈值 45, 很快就能看到久坐提醒) */
    s_data.steps        = 1240;
    s_data.distance_m   = (uint16_t)((1240u * 65u) / 100u);
    s_data.calories     = (uint16_t)((1240u * 4u) / 100u);
    s_data.active_min   = 18;
    s_data.sitting      = true;
    s_data.sit_minutes  = 30;
    s_data.sit_left_min = 15;

    /* 近 7 天步数(测试数据) */
    const uint16_t week[7] = {6120, 8340, 5210, 9870, 7240, 4250, 1240};
    memcpy(s_data.week_steps, week, sizeof(week));

    /* 体温 24 小时趋势: 相对基线的偏差(×0.1 ℃), 做成一条昼夜曲线 */
    for (int i = 0; i < 24; i++)
    {
        s_data.temp_trend[i] = (int8_t)((i >= 6 && i <= 22) ? ((i - 14) / 2) : -8);
    }

    s_dirty = APP_DIRTY_ALL;
}

/**
 * @brief   取一份数据快照给界面用
 * @note    加锁拷贝, 避免界面读到写了一半的数据
 */
void app_data_snapshot(app_data_t *out)
{
    if (out == NULL) return;

    app_data_lock();
    memcpy(out, &s_data, sizeof(app_data_t));
    app_data_unlock();
}

/**
 * @brief   取出并清空"数据已变"标志
 * @retval  变更位掩码(APP_DIRTY_xxx 的组合)
 */
uint32_t app_data_take_dirty(void)
{
    uint32_t v;

    app_data_lock();
    v = s_dirty;
    s_dirty = 0;
    app_data_unlock();

    return v;
}

/**
 * @brief   加锁(批量修改或需要一致读取时使用, 支持嵌套)
 */
void app_data_lock(void)
{
    if (s_lock != NULL)
    {
        xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
    }
}

/**
 * @brief   解锁
 */
void app_data_unlock(void)
{
    if (s_lock != NULL)
    {
        xSemaphoreGiveRecursive(s_lock);
    }
}

/*==============================================================================
 *  时钟
 *============================================================================*/

/**
 * @brief   时间前进 1 秒
 * @note    由核 0 的 sys 任务每秒调用一次; 跨分/跨时/跨日自动进位
 */
void app_data_clock_tick(void)
{
    app_data_lock();

    if (++s_data.second >= 60)
    {
        s_data.second = 0;

        if (++s_data.minute >= 60)
        {
            s_data.minute = 0;

            if (++s_data.hour >= 24)
            {
                s_data.hour    = 0;
                s_data.weekday = (uint8_t)((s_data.weekday + 1) % 7);

                if (++s_data.day > 30)
                {
                    s_data.day = 1;

                    if (++s_data.month > 12) s_data.month = 1;
                }
            }
        }

        s_dirty |= APP_DIRTY_CLOCK;
    }

    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

/*==============================================================================
 *  传感器/算法侧写入接口
 *============================================================================*/

void app_data_set_clock(uint16_t year, uint8_t month, uint8_t day,
                        uint8_t weekday, uint8_t hour, uint8_t minute, uint8_t second)
{
    app_data_lock();
    s_data.year    = year;
    s_data.month   = month;
    s_data.day     = day;
    s_data.weekday = weekday;
    s_data.hour    = hour;
    s_data.minute  = minute;
    s_data.second  = second;
    s_dirty |= APP_DIRTY_CLOCK;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

/**
 * @brief   写入步数(由计步算法调用)
 * @note    距离与热量按经验公式估算: 步长 0.65 m, 0.04 kcal/步
 */
void app_data_set_steps(uint32_t steps)
{
    app_data_lock();
    s_data.steps      = steps;
    s_data.distance_m = (uint16_t)((uint32_t)(steps * 65u) / 100u);      /* 米 */
    s_data.calories   = (uint16_t)((steps * 4u) / 100u);                 /* kcal */
    s_data.week_steps[6] = (uint16_t)((steps > 0xFFFFu) ? 0xFFFFu : steps);
    s_dirty |= APP_DIRTY_SPORT;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

void app_data_set_active_min(uint16_t minutes)
{
    app_data_lock();
    s_data.active_min = minutes;
    s_dirty |= APP_DIRTY_SPORT;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

/**
 * @brief   写入心率与信号质量
 * @note    只更新数值, 不改变 hr_state —— 状态由测量流程(sys 任务)决定,
 *          否则算法每 0.5 s 写一次就会把"测量中"覆盖掉
 */
void app_data_set_heart_rate(uint8_t bpm, uint8_t quality)
{
    app_data_lock();
    s_data.hr_bpm     = bpm;
    s_data.hr_quality = quality;
    s_dirty |= APP_DIRTY_HR;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

/**
 * @brief   只更新信号质量
 */
void app_data_set_hr_quality(uint8_t quality)
{
    app_data_lock();
    s_data.hr_quality = quality;
    s_dirty |= APP_DIRTY_HR;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

void app_data_set_spo2(uint8_t spo2)
{
    app_data_lock();
    s_data.spo2 = spo2;
    s_dirty |= APP_DIRTY_HR;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

void app_data_set_hr_state(uint8_t state)
{
    app_data_lock();
    s_data.hr_state = state;
    s_dirty |= APP_DIRTY_HR;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

/**
 * @brief   写入体温(TMP117 读数)
 * @param   temp_x10 : 温度 ×10, 例如 365 表示 36.5 ℃
 */
void app_data_set_body_temp(int16_t temp_x10)
{
    app_data_lock();
    s_data.temp_x10 = temp_x10;
    s_dirty |= APP_DIRTY_TEMP;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

/**
 * @brief   写入久坐状态(由久坐状态机调用)
 */
void app_data_set_sit(uint16_t minutes, bool sitting)
{
    app_data_lock();
    s_data.sit_minutes = minutes;
    s_data.sitting     = sitting;
    s_data.sit_left_min = (s_data.sit_threshold > minutes) ? (s_data.sit_threshold - minutes) : 0;

    if (minutes == 0)
    {
        s_sit_notified = 0;                     /* 起身后清掉提醒标志 */
    }

    s_dirty |= APP_DIRTY_SEDENTARY;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

void app_data_set_sync(bool ok)
{
    app_data_lock();
    s_data.sync_ok = ok;
    s_dirty |= APP_DIRTY_CLOCK;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

void app_data_set_week_steps(const uint16_t *steps7)
{
    if (steps7 == NULL) return;

    app_data_lock();
    memcpy(s_data.week_steps, steps7, sizeof(s_data.week_steps));
    s_dirty |= APP_DIRTY_SPORT;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

void app_data_set_brightness(uint8_t percent)
{
    app_data_lock();
    s_data.brightness = percent;
    s_dirty |= APP_DIRTY_SETTINGS;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

void app_data_set_vib_level(uint8_t percent)
{
    app_data_lock();
    s_data.vib_level = percent;
    s_dirty |= APP_DIRTY_SETTINGS;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

void app_data_set_sit_threshold(uint16_t minutes)
{
    app_data_lock();
    s_data.sit_threshold     = minutes;
    s_data.sit_threshold_cfg = minutes;
    s_data.sit_left_min      = (minutes > s_data.sit_minutes) ? (minutes - s_data.sit_minutes) : 0;
    s_sit_notified = 0;
    s_dirty |= (APP_DIRTY_SETTINGS | APP_DIRTY_SEDENTARY);
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

void app_data_set_wrist_on(bool on)
{
    app_data_lock();
    s_data.wrist_on = on;
    s_dirty |= APP_DIRTY_SETTINGS;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

void app_data_set_sync_interval(uint16_t minutes)
{
    app_data_lock();
    s_data.sync_interval_min = minutes;
    s_dirty |= APP_DIRTY_SETTINGS;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

/**
 * @brief   恢复出厂设置(只复位设置项, 不清统计)
 */
void app_data_factory_reset(void)
{
    app_data_lock();
    data_defaults();
    s_sit_notified = 0;
    s_dirty |= (APP_DIRTY_SETTINGS | APP_DIRTY_SEDENTARY);
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

/*==============================================================================
 *  心率血氧测量流程
 *============================================================================*/

/**
 * @brief   发起一次心率血氧测量
 * @note    界面先本地置"测量中", 让胶囊立刻变成倒计时; 真正的 5 s 流程
 *          由命令队列交给核 0 的 sys 任务执行(见 task_sys.c)
 */
void app_data_request_hr_measure(void)
{
    app_data_lock();
    s_meas_left_s     = 5;                          /* 测量时长 5 s */
    s_data.hr_state   = APP_HR_STATE_MEASURING;
    s_data.hr_quality = 0;
    s_dirty |= APP_DIRTY_HR;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

void app_data_cancel_hr_measure(void)
{
    app_data_lock();
    s_meas_left_s   = 0;
    s_data.hr_state = APP_HR_STATE_IDLE;
    s_dirty |= APP_DIRTY_HR;
    app_data_unlock();

    app_evt_set(APP_EVT_DATA);
}

bool app_data_hr_measuring(void)
{
    bool measuring;

    app_data_lock();
    measuring = (s_data.hr_state == APP_HR_STATE_MEASURING);
    app_data_unlock();

    return measuring;
}

uint16_t app_data_hr_measure_left(void)
{
    uint16_t left;

    app_data_lock();
    left = s_meas_left_s;
    app_data_unlock();

    return left;
}

/**
 * @brief   测量倒计时 1 秒
 * @note    由 sys 任务每秒调用; 返回 true 表示本轮倒计时结束(该出结果了)
 * @retval  true: 本轮测量结束
 */
bool app_data_hr_measure_step(void)
{
    bool finished = false;

    app_data_lock();

    if (s_data.hr_state == APP_HR_STATE_MEASURING)
    {
        if (s_meas_left_s > 0)
        {
            s_meas_left_s--;
        }

        if (s_meas_left_s == 0)
        {
            finished = true;
        }

        s_dirty |= APP_DIRTY_HR;
    }

    app_data_unlock();

    app_evt_set(APP_EVT_DATA);

    return finished;
}

/*==============================================================================
 *  久坐提醒
 *============================================================================*/

/**
 * @brief   标记"久坐提醒该弹了"
 * @note    由核 0 的久坐状态机在到达阈值时调用, 并同时置 APP_EVT_SIT_ALERT
 */
void app_data_sit_alert_raise(void)
{
    app_data_lock();
    s_sit_notified = 1;
    app_data_unlock();
}

/**
 * @brief   查询"久坐提醒是否该弹了"(界面调用)
 * @note    弹过一次后置标志, 直到用户起身(minutes 归零)才复位
 */
bool app_data_sit_alert_pending(void)
{
    bool pending;

    app_data_lock();
    pending = (s_sit_notified != 0)
           && (s_data.sit_minutes >= s_data.sit_threshold)
           && (s_data.sitting);
    if (pending)
    {
        s_sit_notified = 0;
    }
    app_data_unlock();

    return pending;
}
