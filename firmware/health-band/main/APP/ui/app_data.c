/**
 ****************************************************************************************************
 * @file        app_data.c
 * @brief       应用数据层实现: 数据模型、互斥访问、传感器写入接口、测试数据生成
 ****************************************************************************************************
 */

#include "app_data.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/*==============================================================================
 *  内部变量
 *============================================================================*/
static app_data_t       s_data;                 /* 唯一的数据实例 */
static SemaphoreHandle_t s_lock = NULL;         /* 递归互斥锁: 允许嵌套加锁 */
static uint32_t         s_dirty = APP_DIRTY_ALL;/* 数据变更标志 */
static bool             s_demo_enabled = true;  /* 测试数据开关 */
static uint32_t         s_rand = 0x12345678u;   /* 测试数据用的伪随机种子 */
static uint16_t         s_meas_left_s = 0;      /* 心率测量剩余秒数 */
static uint8_t          s_sit_notified = 0;    /* 本次久坐是否已经提醒过 */

/*==============================================================================
 *  内部工具
 *============================================================================*/

/**
 * @brief   简单的线性同余随机数(测试数据用, 不追求质量)
 * @param   max : 上限(不含)
 * @retval  0 ~ max-1
 */
static uint32_t data_rand(uint32_t max)
{
    s_rand = s_rand * 1103515245u + 12345u;

    return ((s_rand >> 16) % max);
}

/**
 * @brief   把设置项恢复为出厂默认值(调用者需已持有锁)
 * @param   无
 * @retval  无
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
 * @note    在 lvgl_demo() 中、创建界面之前调用一次
 * @param   无
 * @retval  无
 */
void app_data_init(void)
{
    if (s_lock == NULL)
    {
        s_lock = xSemaphoreCreateRecursiveMutex();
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

    /* 测试数据初始状态: 已坐 30 分钟, 阈值 45 分钟, 很快就能看到久坐提醒 */
    s_data.sitting      = true;
    s_data.sit_minutes  = 30;
    s_data.sit_left_min = 15;

    /* 近 7 天步数(测试数据) */
    const uint16_t week[7] = {6120, 8340, 5210, 9870, 7240, 4250, 0};
    memcpy(s_data.week_steps, week, sizeof(week));

    s_dirty = APP_DIRTY_ALL;
}

/**
 * @brief   取一份数据快照给界面用
 * @note    加锁拷贝, 避免界面读到写了一半的数据
 * @param   out : 输出缓冲区
 * @retval  无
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
 * @param   无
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
 * @param   无
 * @retval  无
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
 * @param   无
 * @retval  无
 */
void app_data_unlock(void)
{
    if (s_lock != NULL)
    {
        xSemaphoreGiveRecursive(s_lock);
    }
}

/*==============================================================================
 *  传感器/算法侧写入接口
 *============================================================================*/

/**
 * @brief   写入时间(由 RTC 或网络对时任务调用)
 */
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
}

/**
 * @brief   写入步数(由 MPU6050 采样 + 计步算法调用)
 * @note    距离与热量按经验公式估算: 步长 0.65 m, 0.04 kcal/步
 * @param   steps : 今日累计步数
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
}

/**
 * @brief   写入活跃时长(分钟)
 */
void app_data_set_active_min(uint16_t minutes)
{
    app_data_lock();
    s_data.active_min = minutes;
    s_dirty |= APP_DIRTY_SPORT;
    app_data_unlock();
}

/**
 * @brief   写入心率与信号质量(由 MAX30102 采集 + 峰值检测算法调用)
 * @param   bpm     : 心率值
 * @param   quality : 信号质量 0~100, 低于 50 时界面应显示"信号弱"
 */
void app_data_set_heart_rate(uint8_t bpm, uint8_t quality)
{
    app_data_lock();
    s_data.hr_bpm     = bpm;
    s_data.hr_quality = quality;
    s_data.hr_state   = (quality >= 50) ? APP_HR_STATE_OK : APP_HR_STATE_FAIL;
    s_dirty |= APP_DIRTY_HR;
    app_data_unlock();
}

/**
 * @brief   写入血氧饱和度
 */
void app_data_set_spo2(uint8_t spo2)
{
    app_data_lock();
    s_data.spo2 = spo2;
    s_dirty |= APP_DIRTY_HR;
    app_data_unlock();
}

/**
 * @brief   写入心率测量状态
 */
void app_data_set_hr_state(uint8_t state)
{
    app_data_lock();
    s_data.hr_state = state;
    s_dirty |= APP_DIRTY_HR;
    app_data_unlock();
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
}

/**
 * @brief   写入久坐状态(由久坐状态机调用)
 * @param   minutes : 已连续久坐分钟
 * @param   sitting : 是否处于久坐状态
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
}

/**
 * @brief   写入同步状态
 */
void app_data_set_sync(bool ok)
{
    app_data_lock();
    s_data.sync_ok = ok;
    s_dirty |= APP_DIRTY_CLOCK;
    app_data_unlock();
}

/**
 * @brief   写入近 7 天步数
 */
void app_data_set_week_steps(const uint16_t *steps7)
{
    if (steps7 == NULL) return;

    app_data_lock();
    memcpy(s_data.week_steps, steps7, sizeof(s_data.week_steps));
    s_dirty |= APP_DIRTY_SPORT;
    app_data_unlock();
}

/**
 * @brief   设置亮度
 */
void app_data_set_brightness(uint8_t percent)
{
    app_data_lock();
    s_data.brightness = percent;
    s_dirty |= APP_DIRTY_SETTINGS;
    app_data_unlock();
}

/**
 * @brief   设置震动强度
 */
void app_data_set_vib_level(uint8_t percent)
{
    app_data_lock();
    s_data.vib_level = percent;
    s_dirty |= APP_DIRTY_SETTINGS;
    app_data_unlock();
}

/**
 * @brief   设置久坐提醒阈值
 */
void app_data_set_sit_threshold(uint16_t minutes)
{
    app_data_lock();
    s_data.sit_threshold     = minutes;
    s_data.sit_threshold_cfg = minutes;
    s_data.sit_left_min      = (minutes > s_data.sit_minutes) ? (minutes - s_data.sit_minutes) : 0;
    s_sit_notified = 0;
    s_dirty |= (APP_DIRTY_SETTINGS | APP_DIRTY_SEDENTARY);
    app_data_unlock();
}

/**
 * @brief   设置抬腕亮屏
 */
void app_data_set_wrist_on(bool on)
{
    app_data_lock();
    s_data.wrist_on = on;
    s_dirty |= APP_DIRTY_SETTINGS;
    app_data_unlock();
}

/**
 * @brief   设置同步间隔
 */
void app_data_set_sync_interval(uint16_t minutes)
{
    app_data_lock();
    s_data.sync_interval_min = minutes;
    s_dirty |= APP_DIRTY_SETTINGS;
    app_data_unlock();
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
}

/*==============================================================================
 *  心率测量流程
 *============================================================================*/

/**
 * @brief   发起一次心率血氧测量
 * @note    真实硬件上这里应通知 MAX30102 采集任务开始采 10 s 原始波形
 */
void app_data_request_hr_measure(void)
{
    app_data_lock();
    s_meas_left_s   = 5;                            /* 测试数据: 5 秒后出结果 */
    s_data.hr_state = APP_HR_STATE_MEASURING;
    s_data.hr_quality = 0;
    s_dirty |= APP_DIRTY_HR;
    app_data_unlock();
}

/**
 * @brief   取消测量
 */
void app_data_cancel_hr_measure(void)
{
    app_data_lock();
    s_meas_left_s   = 0;
    s_data.hr_state = APP_HR_STATE_IDLE;
    s_dirty |= APP_DIRTY_HR;
    app_data_unlock();
}

/**
 * @brief   是否正在测量
 * @retval  true: 测量中
 */
bool app_data_hr_measuring(void)
{
    bool measuring;

    app_data_lock();
    measuring = (s_data.hr_state == APP_HR_STATE_MEASURING);
    app_data_unlock();

    return measuring;
}

/**
 * @brief   测量还剩多少秒
 * @note    界面上的"测量中 00:06"胶囊用它显示倒计时
 * @retval  剩余秒数
 */
uint16_t app_data_hr_measure_left(void)
{
    uint16_t left;

    app_data_lock();
    left = s_meas_left_s;
    app_data_unlock();

    return left;
}

/**
 * @brief   推进一次测量流程(每秒调用一次)
 * @note    接真实传感器后, 由采集任务在拿到 10 s 波形并算完后调用
 *          app_data_set_heart_rate() / app_data_set_spo2(), 本函数只做倒计时
 */
void app_data_hr_measure_tick(void)
{
    app_data_lock();

    if (s_data.hr_state == APP_HR_STATE_MEASURING)
    {
        if (s_meas_left_s > 0)
        {
            s_meas_left_s--;
        }
        else
        {
            /* 测试数据: 生成一个看起来合理的心率与血氧, 并给出信号质量 */
            s_data.hr_bpm     = (uint8_t)(66 + data_rand(24));
            s_data.spo2       = (uint8_t)(96 + data_rand(4));
            s_data.hr_quality = (uint8_t)(62 + data_rand(38));
            s_data.hr_state   = APP_HR_STATE_OK;
            s_dirty |= APP_DIRTY_HR;
        }
    }

    app_data_unlock();
}

/*==============================================================================
 *  测试数据
 *============================================================================*/

/**
 * @brief   开关测试数据
 * @param   en : true 使用测试数据; false 由真实传感器驱动
 */
void app_data_demo_set_enabled(bool en)
{
    s_demo_enabled = en;
}

/**
 * @brief   测试数据是否启用
 * @retval  true: 启用
 */
bool app_data_demo_enabled(void)
{
    return s_demo_enabled;
}

/**
 * @brief   生成一秒钟的测试数据
 * @note    由界面任务的 1 s 定时器调用。接入真实传感器后把 s_demo_enabled 置 false,
 *          或者直接删掉对本函数的调用即可。
 *          逻辑尽量"像真的": 秒表走字、步数只增不减、心率小幅抖动、体温缓慢漂移、
 *          久坐到阈值后由界面弹出提醒。
 * @param   无
 * @retval  无
 */
void app_data_demo_tick(void)
{
    if (!s_demo_enabled)
    {
        return;
    }

    app_data_lock();

    /* ---- 1. 时间走一秒 ---- */
    if (++s_data.second >= 60)
    {
        s_data.second = 0;
        if (++s_data.minute >= 60)
        {
            s_data.minute = 0;
            if (++s_data.hour >= 24)
            {
                s_data.hour = 0;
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

    /* ---- 2. 计步: 每秒随机走 0~2 步 ---- */
    {
        uint32_t inc = data_rand(3);

        if (inc > 0)
        {
            s_data.steps      += inc;
            s_data.distance_m  = (uint16_t)((uint32_t)(s_data.steps * 65u) / 100u);
            s_data.calories    = (uint16_t)((s_data.steps * 4u) / 100u);
            s_data.week_steps[6] = (uint16_t)s_data.steps;
            s_dirty |= APP_DIRTY_SPORT;
        }
    }

    /* ---- 3. 心率: 测量中推进倒计时; 空闲时小幅抖动 ---- */
    if (s_data.hr_state == APP_HR_STATE_MEASURING)
    {
        app_data_unlock();              /* hr_measure_tick 内部自己加锁 */
        app_data_hr_measure_tick();
        app_data_lock();
    }
    else if (s_data.hr_state == APP_HR_STATE_OK)
    {
        int16_t bpm = (int16_t)s_data.hr_bpm + (int16_t)data_rand(5) - 2;

        if (bpm < 60)  bpm = 60;
        if (bpm > 110) bpm = 110;
        s_data.hr_bpm = (uint8_t)bpm;
        s_dirty |= APP_DIRTY_HR;
    }

    /* ---- 4. 体温: 在基线附近缓慢漂移 ---- */
    {
        int16_t t = s_data.temp_x10 + (int16_t)data_rand(3) - 1;

        if (t < 355) t = 355;
        if (t > 375) t = 375;
        s_data.temp_x10 = t;
        s_dirty |= APP_DIRTY_TEMP;
    }

    /* ---- 5. 久坐: 计时累加, 到阈值由界面弹窗 ---- */
    if (s_data.sitting)
    {
        s_data.sit_minutes++;
        s_data.sit_left_min = (s_data.sit_threshold > s_data.sit_minutes)
                            ? (s_data.sit_threshold - s_data.sit_minutes) : 0;

        if (s_data.sit_minutes >= s_data.sit_threshold)
        {
            s_sit_notified = 1;         /* 界面据此弹出提醒 */
        }
        s_dirty |= APP_DIRTY_SEDENTARY;
    }

    app_data_unlock();
}

/**
 * @brief   查询"久坐提醒是否该弹了"(界面调用)
 * @note    弹过一次后置标志, 直到用户起身(minutes 归零)才复位
 * @param   无
 * @retval  true: 需要弹出久坐提醒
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
