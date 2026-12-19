/**
 ****************************************************************************************************
 * @file        algo.c
 * @brief       计步 / 心率 / 血氧 / 体温算法实现
 ****************************************************************************************************
 */

#include "algo.h"

#include <math.h>
#include <string.h>

#include "app_data.h"
#include "esp_timer.h"

/*==============================================================================
 *  算法参数
 *============================================================================*/
#define STEP_DEV_THRESHOLD_MG   90          /* 加速度偏离重力的阈值 */
#define STEP_RELEASE_MG         30          /* 回落到该值以下才允许识别下一步 */
#define STEP_REFRACTORY_US      280000      /* 不应期 280 ms(对应最快 214 步/分) */
#define STEP_LP_ALPHA           0.05f       /* 重力低通系数 */

#define PPG_DC_ALPHA            0.02f       /* 直流分量跟踪系数 */
#define PPG_PEAK_REFRACTORY_US  300000      /* 峰值不应期 300 ms(对应最快 200 bpm) */
#define PPG_AMP_MIN             150.0f      /* 交流幅度低于此值认为没戴好 */
#define PPG_BPM_MIN             40.0f
#define PPG_BPM_MAX             180.0f

#define TEMP_LP_ALPHA           0.15f       /* 体温一阶低通系数 */

#define ACTIVE_STEP_PER_MIN     20          /* 一分钟内超过 20 步算"活跃" */

/*==============================================================================
 *  内部状态
 *============================================================================*/
static algo_result_t s_res;

/* ---- 计步 ---- */
static float    s_grav_mg      = 1000.0f;   /* 重力低通值 */
static bool     s_step_armed   = true;      /* 是否处于"可以识别下一步"的状态 */
static int64_t  s_last_step_us = 0;
static uint32_t s_step_win     = 0;         /* 本分钟窗口内步数 */
static int64_t  s_win_start_us = 0;

/* ---- PPG ---- */
static float    s_ir_dc        = 100000.0f;
static float    s_red_dc       = 80000.0f;
static float    s_ir_max       = 0.0f;
static float    s_ir_min       = 0.0f;
static float    s_red_max      = 0.0f;
static float    s_red_min      = 0.0f;
static int64_t  s_win_ppg_us   = 0;
static bool     s_peak_state   = false;
static int64_t  s_last_peak_us = 0;
static float    s_bpm_f        = 0.0f;

/* ---- 体温 ---- */
static float    s_temp_f       = 362.0f;
static bool     s_temp_ready   = false;

/* ---- 已发布值(用于"只写变化项", 避免刷屏) ---- */
static uint32_t s_pub_steps    = 0xFFFFFFFFu;
static uint16_t s_pub_active   = 0xFFFFu;
static uint8_t  s_pub_bpm      = 0xFFu;
static uint8_t  s_pub_spo2     = 0xFFu;
static uint8_t  s_pub_quality  = 0xFFu;
static int16_t  s_pub_temp     = 0x7FFF;

/**
 * @brief   复位算法
 * @param   base_steps : 开机时数据层已有的步数(算法在此基础上累加)
 */
void algo_init(uint32_t base_steps)
{
    memset(&s_res, 0, sizeof(s_res));

    s_res.steps      = base_steps;
    s_res.temp_x10   = 362;
    s_res.spo2       = 98;
    s_res.quality    = 0;
    s_res.hr_valid   = false;

    s_grav_mg        = 1000.0f;
    s_step_armed     = true;
    s_last_step_us   = 0;
    s_step_win       = 0;
    s_win_start_us   = esp_timer_get_time();

    s_ir_dc          = 100000.0f;
    s_red_dc         = 80000.0f;
    s_ir_max         = 0.0f;
    s_ir_min         = 0.0f;
    s_red_max        = 0.0f;
    s_red_min        = 0.0f;
    s_win_ppg_us     = esp_timer_get_time();
    s_peak_state     = false;
    s_last_peak_us   = 0;
    s_bpm_f          = 0.0f;

    s_temp_ready     = false;

    s_pub_steps      = 0xFFFFFFFFu;
    s_pub_active     = 0xFFFFu;
    s_pub_bpm        = 0xFFu;
    s_pub_spo2       = 0xFFu;
    s_pub_quality    = 0xFFu;
    s_pub_temp       = 0x7FFF;
}

/**
 * @brief   读只读结果
 */
const algo_result_t *algo_result(void)
{
    return &s_res;
}

/*==============================================================================
 *  计步
 *============================================================================*/

/**
 * @brief   喂一个加速度样本(50 Hz)
 * @note    做法: 用低通分离出重力分量, 偏离重力超过阈值的"波峰"计一步;
 *          不应期防止一个波峰被数成两步; 回落到释放阈值以下才允许下一步。
 * @param   s : 加速度样本(mg)
 */
void algo_feed_motion(const motion_sample_t *s)
{
    if (s == NULL)
    {
        return;
    }

    int64_t now   = esp_timer_get_time();
    float   mag   = sqrtf((float)s->ax * (float)s->ax +
                          (float)s->ay * (float)s->ay +
                          (float)s->az * (float)s->az);
    float   dev;

    s_grav_mg += STEP_LP_ALPHA * (mag - s_grav_mg);
    dev = mag - s_grav_mg;

    if (s_step_armed && (dev > STEP_DEV_THRESHOLD_MG) &&
        ((now - s_last_step_us) > STEP_REFRACTORY_US))
    {
        s_step_armed   = false;
        s_last_step_us = now;

        s_res.steps++;
        s_step_win++;
    }
    else if (dev < STEP_RELEASE_MG)
    {
        s_step_armed = true;
    }

    /* 每满 60 s 结算一次活跃分钟 */
    if ((now - s_win_start_us) >= 60000000LL)
    {
        if (s_step_win >= ACTIVE_STEP_PER_MIN)
        {
            s_res.active_min++;
        }

        s_step_win     = 0;
        s_win_start_us = now;
    }
}

/*==============================================================================
 *  心率 / 血氧
 *============================================================================*/

/**
 * @brief   喂一个 PPG 样本(100 Hz)
 * @note    1. 直流跟踪: 一阶低通得到 DC, 原始值减 DC 得到 AC(血容积搏动);
 *          2. 峰值检测: 每 1 s 统计一次 AC 的峰谷, 取中值作阈值, 上升沿穿越即一个心跳;
 *          3. 心率: 由相邻峰值间隔换算, 再做指数平滑;
 *          4. 血氧: R = (AC_red/DC_red) / (AC_ir/DC_ir), SpO2 ≈ 110 - 25R(经验公式);
 *          5. 信号质量: 由 AC 幅度决定, 幅度太小说明没戴紧/信号弱。
 * @param   s : PPG 样本
 */
void algo_feed_ppg(const ppg_sample_t *s)
{
    if (s == NULL)
    {
        return;
    }

    int64_t now    = esp_timer_get_time();
    float   ir     = (float)s->ir;
    float   red    = (float)s->red;
    float   ac_ir;
    float   ac_red;
    float   amp_ir;
    float   amp_red;

    /* 1. 直流跟踪 */
    s_ir_dc  += PPG_DC_ALPHA * (ir  - s_ir_dc);
    s_red_dc += PPG_DC_ALPHA * (red - s_red_dc);

    ac_ir  = ir  - s_ir_dc;
    ac_red = red - s_red_dc;

    /* 2. 每 1 s 重置一次峰谷统计窗口 */
    if ((now - s_win_ppg_us) >= 1000000LL)
    {
        s_ir_max  = ac_ir;
        s_ir_min  = ac_ir;
        s_red_max = ac_red;
        s_red_min = ac_red;
        s_win_ppg_us = now;

        amp_ir  = (s_ir_max  - s_ir_min)  * 0.5f;
        amp_red = (s_red_max - s_red_min) * 0.5f;

        /* 5. 信号质量: 幅度 3000 计数值约等于 100 分 */
        if (amp_ir < PPG_AMP_MIN)
        {
            s_res.quality = 0;
        }
        else
        {
            float q = amp_ir / 30.0f;

            s_res.quality = (uint8_t)((q > 100.0f) ? 100.0f : q);
        }

        /* 4. 血氧(只在信号够强时更新) */
        if ((amp_ir > PPG_AMP_MIN) && (s_ir_dc > 1.0f) && (s_red_dc > 1.0f))
        {
            float r    = (amp_red / s_red_dc) / (amp_ir / s_ir_dc);
            float spo2 = 110.0f - 25.0f * r;

            if (spo2 > 100.0f) spo2 = 100.0f;
            if (spo2 < 90.0f)  spo2 = 90.0f;

            s_res.spo2 = (uint8_t)(spo2 + 0.5f);
        }
    }

    if (ac_ir > s_ir_max) s_ir_max = ac_ir;
    if (ac_ir < s_ir_min) s_ir_min = ac_ir;
    if (ac_red > s_red_max) s_red_max = ac_red;
    if (ac_red < s_red_min) s_red_min = ac_red;

    /* 3. 峰值检测(上升沿穿越中值 + 不应期) */
    {
        float thresh = (s_ir_max + s_ir_min) * 0.5f;

        if (!s_peak_state && (ac_ir > thresh))
        {
            s_peak_state = true;

            if (s_last_peak_us != 0)
            {
                float interval_us = (float)(now - s_last_peak_us);

                if (interval_us > (float)PPG_PEAK_REFRACTORY_US)
                {
                    float bpm = 60000000.0f / interval_us;

                    if ((bpm >= PPG_BPM_MIN) && (bpm <= PPG_BPM_MAX))
                    {
                        if (s_bpm_f < 1.0f)
                        {
                            s_bpm_f = bpm;
                        }
                        else
                        {
                            s_bpm_f = s_bpm_f * 0.7f + bpm * 0.3f;
                        }

                        s_res.bpm      = (uint8_t)(s_bpm_f + 0.5f);
                        s_res.hr_valid = true;
                    }
                }
            }

            s_last_peak_us = now;
        }
        else if (s_peak_state && (ac_ir < thresh))
        {
            s_peak_state = false;
        }
    }
}

/**
 * @brief   喂一个体温样本(1 Hz)
 * @param   temp_x10 : 温度 ×10
 */
void algo_feed_temp(int16_t temp_x10)
{
    if (!s_temp_ready)
    {
        s_temp_f     = (float)temp_x10;
        s_temp_ready = true;
    }
    else
    {
        s_temp_f += TEMP_LP_ALPHA * ((float)temp_x10 - s_temp_f);
    }

    s_res.temp_x10 = (int16_t)(s_temp_f + 0.5f);
}

/*==============================================================================
 *  结果发布
 *============================================================================*/

/**
 * @brief   把算法结果写入数据层
 * @note    只写"变化过"的字段: 数据层每次写入都会置脏标志并唤醒界面任务,
 *          无脑全写会让界面每秒刷新几十次, 白白烧 CPU。
 */
void algo_publish(void)
{
    if (s_res.steps != s_pub_steps)
    {
        s_pub_steps = s_res.steps;
        app_data_set_steps(s_res.steps);
    }

    if (s_res.active_min != s_pub_active)
    {
        s_pub_active = s_res.active_min;
        app_data_set_active_min(s_res.active_min);
    }

    if (s_res.hr_valid && (s_res.bpm != s_pub_bpm))
    {
        s_pub_bpm = s_res.bpm;
        app_data_set_heart_rate(s_res.bpm, s_res.quality);
    }

    if (s_res.hr_valid && (s_res.spo2 != s_pub_spo2))
    {
        s_pub_spo2 = s_res.spo2;
        app_data_set_spo2(s_res.spo2);
    }

    if (s_res.quality != s_pub_quality)
    {
        s_pub_quality = s_res.quality;
        app_data_set_hr_quality(s_res.quality);
    }

    if (s_res.temp_x10 != s_pub_temp)
    {
        s_pub_temp = s_res.temp_x10;
        app_data_set_body_temp(s_res.temp_x10);
    }
}
