/**
 ****************************************************************************************************
 * @file        lvgl_port.h
 * @brief       LVGL 移植层: 显示 / 触摸 / 时基(只做初始化, 不含业务)
 ****************************************************************************************************
 * @attention
 *
 *  与 02_health_band_ui 的区别:
 *      原工程 lvgl_demo() 里既做初始化, 又跑 lv_timer_handler() 的死循环;
 *      本工程把"初始化"留在 app_main(核 0, 建任务之前),
 *      把"跑 lv_timer_handler()"搬进核 1 的 ui 任务(task_ui.c)。
 *
 *  这样 LVGL 的所有调用都发生在 ui 任务里, 符合"LVGL 非线程安全"的约束。
 *
 ****************************************************************************************************
 */

#ifndef __LVGL_PORT_H
#define __LVGL_PORT_H

#include "lvgl.h"

void        lvgl_port_init(void);           /* 初始化 LVGL + LCD + 触摸(不建时基) */
lv_disp_t  *lv_port_disp_init(void);        /* 初始化并注册显示设备 */
lv_indev_t *lv_port_indev_init(void);       /* 初始化并注册输入设备 */
void        lvgl_port_tick_update(void);    /* 推进 LVGL 时基(必须在 ui 任务里、每次循环调用) */
void        touchpad_read(lv_indev_drv_t *indev_drv, lv_indev_data_t *data);

#endif
