/**
 ****************************************************************************************************
 * @file        app_tasks.h
 * @brief       全部任务入口原型(由 app_rtos.c 统一创建)
 ****************************************************************************************************
 */

#ifndef __APP_TASKS_H
#define __APP_TASKS_H

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* 核 0 (PRO_CPU): 采集/算法/系统服务/通信/监控 */
void task_sensor(void *arg);        /* 传感器采集, 100 Hz 节拍 */
void task_algo(void *arg);          /* 数据处理算法, 事件驱动 */
void task_sys(void *arg);           /* 系统服务: 时钟/久坐/测量/命令 */
void task_comm(void *arg);          /* 数据打包上传(模拟 BLE), 任务通知驱动 */
void task_monitor(void *arg);       /* 双核负载/栈水位监控, 10 s 一次 */

/* 核 1 (APP_CPU): LVGL 界面独占 */
void task_ui(void *arg);            /* LVGL 渲染 + 触摸 + 刷新 */

#endif
