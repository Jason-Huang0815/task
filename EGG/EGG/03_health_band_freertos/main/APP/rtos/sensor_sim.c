/**
 ****************************************************************************************************
 * @file        sensor_sim.c
 * @brief       传感器模拟层实现
 ****************************************************************************************************
 */

#include "sensor_sim.h"

#include <math.h>

#include "esp_random.h"
#include "esp_timer.h"

/*==============================================================================
 *  模拟参数
 *============================================================================*/
#define WALK_PERIOD_S       60          /* 走 60 s */
#define REST_PERIOD_S       90          /* 坐 90 s(留够时间看到久坐提醒) */
#define WALK_CADENCE_HZ     2.0f        /* 步频 2 Hz = 120 步/分钟 */
#define WALK_ACC_AMP_MG     320.0f      /* 走路时 Z 轴波动幅度(mg) */
#define NOISE_ACC_MG        18          /* 静止时噪声(mg) */

#define PPG_DC_IR           100000.0f   /* 红外通道直流分量 */
#define PPG_DC_RED          80000.0f    /* 红光通道直流分量 */
#define PPG_AC_IR           3000.0f     /* 红外通道交流分量(灌注指数约 3%) */
#define PPG_AC_RED          1200.0f     /* 红光通道交流分量 */

/*==============================================================================
 *  内部状态
 *============================================================================*/
static int64_t  s_ppg_last_us  = 0;         /* 上一次 PPG 采样的时间戳(µs) */
static float    s_ppg_phase    = 0.0f;      /* PPG 波形相位 */
static float    s_hr_bpm       = 74.0f;     /* 模拟心率, 随机游走 */
static uint32_t s_hr_hold_s    = 0;         /* 心率保持时间(每 3 s 抖一次) */

/**
 * @brief   取一个 [-range, +range] 的随机整数
 */
static int32_t sim_noise(int32_t range)
{
    return (int32_t)(esp_random() % (uint32_t)(2 * range + 1)) - range;
}

/**
 * @brief   复位模拟器
 */
void sensor_sim_init(void)
{
    s_ppg_last_us = 0;
    s_ppg_phase   = 0.0f;
    s_hr_bpm    = 74.0f;
    s_hr_hold_s = 0;
}

/**
 * @brief   当前是否处于"走路"阶段
 * @note    走 45 s / 坐 45 s 交替, 这样计步和久坐两条逻辑都能在 1 分钟内看到变化
 */
static bool sim_is_walking(float t_s)
{
    uint32_t sec = (uint32_t)t_s;

    return ((sec % (WALK_PERIOD_S + REST_PERIOD_S)) < WALK_PERIOD_S);
}

/**
 * @brief   读一次加速度计(50 Hz)
 * @param   out : 输出样本, 单位 mg
 */
void sensor_sim_motion(motion_sample_t *out)
{
    if (out == NULL)
    {
        return;
    }

    float t_s = (float)esp_timer_get_time() / 1000000.0f;

    if (sim_is_walking(t_s))
    {
        float w = 6.28318f * WALK_CADENCE_HZ * t_s;

        out->ax = (int16_t)(60.0f * sinf(w + 1.0f) + (float)sim_noise(NOISE_ACC_MG));
        out->ay = (int16_t)(80.0f * sinf(w * 0.5f) + (float)sim_noise(NOISE_ACC_MG));
        out->az = (int16_t)(1000.0f + WALK_ACC_AMP_MG * sinf(w) + (float)sim_noise(NOISE_ACC_MG));
    }
    else
    {
        out->ax = (int16_t)sim_noise(NOISE_ACC_MG);
        out->ay = (int16_t)sim_noise(NOISE_ACC_MG);
        out->az = (int16_t)(1000 + sim_noise(NOISE_ACC_MG));
    }
}

/**
 * @brief   读一次 PPG(100 Hz)
 * @note    红外/红光两路正弦波, 频率跟随模拟心率; 加一点噪声让峰值检测不能"作弊"
 * @param   out : 输出样本
 */
void sensor_sim_ppg(ppg_sample_t *out)
{
    if (out == NULL)
    {
        return;
    }

    int64_t now_us = esp_timer_get_time();
    float   dt_s   = (s_ppg_last_us == 0) ? 0.01f : (float)(now_us - s_ppg_last_us) / 1000000.0f;

    s_ppg_last_us = now_us;

    /* 心率每 3 s 抖一次, 范围 62 ~ 88 bpm */
    if (++s_hr_hold_s >= 300)
    {
        s_hr_hold_s = 0;
        s_hr_bpm += (float)sim_noise(2);

        if (s_hr_bpm < 62.0f) s_hr_bpm = 62.0f;
        if (s_hr_bpm > 88.0f) s_hr_bpm = 88.0f;
    }

    s_ppg_phase += 6.28318f * (s_hr_bpm / 60.0f) * dt_s;
    if (s_ppg_phase > 6.28318f)
    {
        s_ppg_phase -= 6.28318f;
    }

    float s = sinf(s_ppg_phase);

    out->ir  = (uint32_t)(PPG_DC_IR  + PPG_AC_IR  * s + (float)sim_noise(150));
    out->red = (uint32_t)(PPG_DC_RED + PPG_AC_RED * s + (float)sim_noise(80));
}

/**
 * @brief   读一次体温(1 Hz)
 * @retval  温度 ×10(362 表示 36.2 ℃)
 */
int16_t sensor_sim_temp_x10(void)
{
    float t_s = (float)esp_timer_get_time() / 1000000.0f;

    /* 以 10 分钟为周期缓慢起伏 ±1.5 ℃, 模拟腕温随环境变化 */
    float v = 362.0f + 15.0f * sinf(6.28318f * t_s / 600.0f) + (float)sim_noise(1);

    return (int16_t)v;
}
