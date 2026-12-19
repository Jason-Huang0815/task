/**
 ****************************************************************************************************
 * @file        app_data.h
 * @brief       应用数据层: 界面显示用的数据模型 + 传感器写入接口(跨核共享)
 ****************************************************************************************************
 * @attention
 *
 *  本模块是"传感器/算法任务"与"界面任务"之间唯一的共享数据, 也是唯一需要跨核加锁的地方:
 *
 *      ┌─────────────────────────┐   写入   ┌───────────┐   读取   ┌──────────┐
 *      │ 核0: 算法/系统服务任务   │ ───────► │ app_data  │ ───────► │ 核1: 界面 │
 *      └─────────────────────────┘  set_xxx └───────────┘ snapshot └──────────┘
 *                                              │
 *                                              └─ 每次写入 → 事件组 APP_EVT_DATA → 唤醒界面任务
 *
 *  - 数据用递归互斥锁保护(允许嵌套加锁), 保证界面读到的永远是"一致的一份快照";
 *  - 温度用"×10 的整数"表示(365 即 36.5 ℃), 避免在嵌入式里到处用浮点;
 *  - 本工程不再包含任何"测试数据生成"代码: 数据全部来自核 0 的采集→算法流水线。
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

/*==============================================================================
 *  生命周期
 *============================================================================*/
void     app_data_init(void);                   /* 初始化数据层(建锁 + 填默认值) */
void     app_data_snapshot(app_data_t *out);    /* 拷贝一份数据给界面用(加锁) */
uint32_t app_data_take_dirty(void);             /* 取出并清空"数据已变"标志 */

void     app_data_lock(void);                   /* 手动加锁(批量修改时用) */
void     app_data_unlock(void);                 /* 手动解锁 */

/*==============================================================================
 *  时钟(核 0 的 sys 任务每秒调用一次)
 *============================================================================*/
void app_data_clock_tick(void);                 /* 时间前进 1 s(跨日/跨月自动进位) */

/*==============================================================================
 *  传感器/算法侧写入接口(核 0 调用)
 *============================================================================*/
void app_data_set_clock(uint16_t year, uint8_t month, uint8_t day,
                        uint8_t weekday, uint8_t hour, uint8_t minute, uint8_t second);
void app_data_set_steps(uint32_t steps);                        /* 计步算法输出 */
void app_data_set_active_min(uint16_t minutes);                 /* 活跃分钟数 */
void app_data_set_heart_rate(uint8_t bpm, uint8_t quality);     /* 心率(不改变测量状态) */
void app_data_set_hr_quality(uint8_t quality);                  /* 只更新信号质量 */
void app_data_set_spo2(uint8_t spo2);                           /* 血氧饱和度 */
void app_data_set_hr_state(uint8_t state);                      /* app_hr_state_t */
void app_data_set_body_temp(int16_t temp_x10);                  /* 体温 ×10 */
void app_data_set_sit(uint16_t minutes, bool sitting);          /* 久坐状态机输出 */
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
 *  心率血氧测量流程
 *    界面(核1) 点"立即测量" → 命令队列 → sys 任务(核0) 启动 → 每秒倒计时 → 出结果
 *============================================================================*/
void     app_data_request_hr_measure(void);     /* 发起一次测量(界面先本地置"测量中") */
void     app_data_cancel_hr_measure(void);      /* 取消测量 */
bool     app_data_hr_measuring(void);           /* 是否正在测量 */
uint16_t app_data_hr_measure_left(void);        /* 测量剩余秒数 */
bool     app_data_hr_measure_step(void);        /* 倒计时 1 s, 返回 true 表示本轮结束 */

/*==============================================================================
 *  久坐提醒
 *============================================================================*/
void app_data_sit_alert_raise(void);            /* 到达阈值: 标记"该弹窗了" */
bool app_data_sit_alert_pending(void);          /* 界面查询并清除该标记 */

#endif
