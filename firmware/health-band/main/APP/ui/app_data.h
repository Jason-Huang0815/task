/**
 ****************************************************************************************************
 * @file        app_data.h
 * @brief       应用数据层: 界面显示用的数据模型 + 传感器预留接口
 ****************************************************************************************************
 * @attention
 *
 *  本模块是"界面"与"传感器/算法"之间唯一的桥梁:
 *
 *      ┌──────────────┐   写入   ┌───────────┐   读取   ┌──────────┐
 *      │ 传感器/算法任务 │ ───────► │ app_data  │ ───────► │  界面任务  │
 *      └──────────────┘   set_xxx └───────────┘ snapshot └──────────┘
 *
 *  - 当前所有数值由 app_data_demo_tick() 生成的"测试数据"驱动, 便于脱离硬件调试界面;
 *  - 后续接入真实传感器时, 只需在对应的采集任务里调用 app_data_set_xxx() 系列函数,
 *    并把 DEMO 数据开关关掉(见 app_data_demo_tick 的说明), 界面代码一行都不用改;
 *  - 数据结构内部加互斥锁, 允许传感器任务(CPU1)写入、界面任务(CPU0)读取。
 *
 ****************************************************************************************************
 */

#ifndef __APP_DATA_H
#define __APP_DATA_H

#include <stdint.h>
#include <stdbool.h>

/*==============================================================================
 *  心率测量状态
 *============================================================================*/
typedef enum
{
    APP_HR_STATE_IDLE = 0,      /* 空闲: 还没测过 */
    APP_HR_STATE_MEASURING,     /* 测量中 */
    APP_HR_STATE_OK,            /* 测量成功 */
    APP_HR_STATE_FAIL           /* 信号太差, 本次结果不可信 */
} app_hr_state_t;

/*==============================================================================
 *  数据变更标志(位), 界面按需刷新, 不必每帧全刷
 *============================================================================*/
#define APP_DIRTY_CLOCK         (1u << 0)       /* 时间 */
#define APP_DIRTY_SPORT         (1u << 1)       /* 运动数据 */
#define APP_DIRTY_HR            (1u << 2)       /* 心率血氧 */
#define APP_DIRTY_TEMP          (1u << 3)       /* 体温 */
#define APP_DIRTY_SEDENTARY     (1u << 4)       /* 久坐 */
#define APP_DIRTY_SETTINGS      (1u << 5)       /* 设置 */
#define APP_DIRTY_ALL           0x3Fu

/*==============================================================================
 *  界面显示用的数据快照
 *  说明: 温度用"×10 的整数"表示(365 即 36.5 ℃), 避免在嵌入式里到处用浮点
 *============================================================================*/
typedef struct
{
    /* ---- 时间与状态栏 ---- */
    uint16_t year;                              /* 年 */
    uint8_t  month;                             /* 月 */
    uint8_t  day;                               /* 日 */
    uint8_t  weekday;                           /* 0=周日 ... 6=周六 */
    uint8_t  hour;                              /* 时 */
    uint8_t  minute;                            /* 分 */
    uint8_t  second;                            /* 秒 */
    uint8_t  battery;                           /* 电量, 课程固定 100 */
    bool     sync_ok;                           /* 同步状态(状态栏图标) */

    /* ---- 运动 ---- */
    uint32_t steps;                             /* 今日步数 */
    uint32_t step_goal;                         /* 目标步数 */
    uint16_t distance_m;                        /* 估算距离(米) */
    uint16_t calories;                          /* 估算热量(kcal) */
    uint16_t active_min;                        /* 活跃时长(分钟) */
    uint16_t week_steps[7];                     /* 近 7 天步数, [6] 是今天 */

    /* ---- 心率血氧 ---- */
    uint8_t  hr_bpm;                            /* 心率 bpm */
    uint8_t  hr_quality;                        /* 信号质量 0~100 */
    uint8_t  spo2;                              /* 血氧饱和度 % */
    uint8_t  hr_state;                          /* app_hr_state_t */

    /* ---- 体温 ---- */
    int16_t  temp_x10;                          /* 腕部皮肤温度 ×10 */
    int16_t  temp_base_x10;                     /* 基线温度 ×10 */
    int8_t   temp_trend[24];                    /* 24 小时趋势: 相对基线的偏差(×0.1 ℃) */

    /* ---- 久坐 ---- */
    uint16_t sit_minutes;                       /* 已连续久坐分钟数 */
    uint16_t sit_threshold;                     /* 提醒阈值(分钟) */
    uint16_t sit_left_min;                      /* 距提醒剩余分钟 */
    bool     sitting;                           /* 是否处于久坐状态 */

    /* ---- 设置项 ---- */
    uint8_t  brightness;                        /* 亮度 0~100 */
    uint8_t  vib_level;                         /* 震动强度 0~100 */
    uint16_t sit_threshold_cfg;                 /* 久坐阈值设置值 */
    bool     wrist_on;                          /* 抬腕亮屏开关 */
    uint16_t sync_interval_min;                 /* 同步间隔(分钟) */
} app_data_t;

#ifdef __cplusplus
extern "C" {
#endif

/*==============================================================================
 *  生命周期
 *============================================================================*/
void app_data_init(void);                                       /* 初始化数据层(建锁 + 填默认值) */
void app_data_snapshot(app_data_t *out);                        /* 拷贝一份数据给界面用(加锁) */
uint32_t app_data_take_dirty(void);                             /* 取出并清空"数据已变"标志 */

void app_data_lock(void);                                       /* 手动加锁(批量修改时用) */
void app_data_unlock(void);                                     /* 手动解锁 */

/*==============================================================================
 *  传感器/算法侧写入接口(后续对接真实硬件时调用)
 *============================================================================*/
void app_data_set_clock(uint16_t year, uint8_t month, uint8_t day,
                        uint8_t weekday, uint8_t hour, uint8_t minute, uint8_t second);
void app_data_set_steps(uint32_t steps);                        /* MPU6050 + 计步算法 */
void app_data_set_active_min(uint16_t minutes);                 /* 活跃分钟数 */
void app_data_set_heart_rate(uint8_t bpm, uint8_t quality);     /* MAX30102 计算得到 */
void app_data_set_spo2(uint8_t spo2);                           /* MAX30102 计算得到 */
void app_data_set_hr_state(uint8_t state);                      /* app_hr_state_t */
void app_data_set_body_temp(int16_t temp_x10);                  /* TMP117 读数 */
void app_data_set_sit(uint16_t minutes, bool sitting);          /* 久坐状态机 */
void app_data_set_sync(bool ok);                                /* 同步结果 */
void app_data_set_week_steps(const uint16_t *steps7);           /* 近 7 天步数 */

/* 设置项 */
void app_data_set_brightness(uint8_t percent);
void app_data_set_vib_level(uint8_t percent);
void app_data_set_sit_threshold(uint16_t minutes);
void app_data_set_wrist_on(bool on);
void app_data_set_sync_interval(uint16_t minutes);
void app_data_factory_reset(void);                              /* 恢复出厂设置 */

/*==============================================================================
 *  测量请求(界面按钮 -> 传感器任务)
 *============================================================================*/
void app_data_request_hr_measure(void);                         /* 请求一次心率血氧测量 */
void app_data_cancel_hr_measure(void);                          /* 取消测量 */
bool app_data_hr_measuring(void);                               /* 是否正在测量 */
uint16_t app_data_hr_measure_left(void);                        /* 测量剩余秒数 */
void app_data_hr_measure_tick(void);                            /* 测量流程推进(由采集任务每秒调用) */

/*==============================================================================
 *  测试数据
 *============================================================================*/
void app_data_demo_tick(void);                                  /* 生成一秒钟的测试数据 */
void app_data_demo_set_enabled(bool en);                        /* 是否启用测试数据(接真实传感器时关掉) */
bool app_data_demo_enabled(void);

/* 久坐提醒查询: 到达阈值后返回一次 true, 界面据此弹窗 */
bool app_data_sit_alert_pending(void);

#ifdef __cplusplus
}
#endif

#endif
