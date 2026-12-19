/**
 ****************************************************************************************************
 * @file        algo.h
 * @brief       传感器数据处理算法: 计步 / 心率 / 血氧 / 体温滤波
 ****************************************************************************************************
 * @attention
 *
 *  算法任务(task_algo.c, 核 0)负责把原始采样变成"界面能直接显示的数字":
 *
 *      加速度(mg) ──► 低通去重力 ──► 阈值 + 不应期 ──► 步数 / 活跃分钟
 *      PPG 原始值 ──► 直流跟踪 ──► 交流峰值检测 ──► 心率 / 信号质量
 *                   └─► 双波长比值 R ──► SpO2
 *      体温 ×10   ──► 一阶低通 ──► 平稳的体温值
 *
 *  这些都是真的在算: 模拟层只给"带噪声的原始波形", 算法层不知道答案。
 *
 ****************************************************************************************************
 */

#ifndef __ALGO_H
#define __ALGO_H

#include <stdbool.h>
#include <stdint.h>

#include "app_ipc.h"

/* 算法输出 */
typedef struct
{
    uint32_t steps;             /* 今日累计步数 */
    uint16_t active_min;        /* 活跃分钟数 */
    uint8_t  bpm;               /* 心率 */
    uint8_t  spo2;              /* 血氧饱和度 */
    uint8_t  quality;           /* PPG 信号质量 0~100 */
    int16_t  temp_x10;          /* 体温 ×10 */
    bool     hr_valid;          /* 心率是否已经算出有效值 */
} algo_result_t;

void algo_init(uint32_t base_steps);                    /* 复位算法, base_steps 为开机时已有步数 */
void algo_feed_motion(const motion_sample_t *s);        /* 喂一个加速度样本(50 Hz) */
void algo_feed_ppg(const ppg_sample_t *s);              /* 喂一个 PPG 样本(100 Hz) */
void algo_feed_temp(int16_t temp_x10);                  /* 喂一个体温样本(1 Hz) */
void algo_publish(void);                                /* 结果写入数据层(仅写变化项) */
const algo_result_t *algo_result(void);                 /* 只读查询当前结果 */

#endif
