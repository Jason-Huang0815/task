/**
 ****************************************************************************************************
 * @file        ui_page.h
 * @brief       页面统一接口: 每个页面实现 create / update / on_enter / on_leave 四个函数
 ****************************************************************************************************
 * @attention
 *
 *  参考课程设计 4.7 节: "每个页面是一个 Screen 子类, onCreate 建控件, onEnter 刷新数据,
 *  onLeave 停定时器"。这里用函数指针表达同样的生命周期, 但页面不销毁(切回来时保留滚动位置):
 *
 *      create   : 首次创建控件, 返回页面根对象
 *      update   : 数据变化时刷新显示(界面任务 5 Hz 调用)
 *      on_enter : 切到本页时调用
 *      on_leave : 切走时调用
 *
 ****************************************************************************************************
 */

#ifndef __UI_PAGE_H
#define __UI_PAGE_H

#include "lvgl.h"
#include "ui_theme.h"
#include "app_data.h"

typedef struct
{
    const char *name;                                   /* 页面名称(中文, 显示在状态栏) */
    lv_obj_t *(*create)(lv_obj_t *parent);              /* 创建控件, parent 为页面容器 */
    void (*update)(lv_obj_t *root, const app_data_t *d);/* 用最新数据刷新显示 */
    void (*on_enter)(lv_obj_t *root);                   /* 进入页面 */
    void (*on_leave)(lv_obj_t *root);                   /* 离开页面 */
} ui_page_t;

/* 六个页面(定义在各自的 .c 文件里) */
extern const ui_page_t ui_page_watchface;   /* 表盘 */
extern const ui_page_t ui_page_sport;       /* 运动 */
extern const ui_page_t ui_page_hr;          /* 心率血氧 */
extern const ui_page_t ui_page_temp;        /* 体温 */
extern const ui_page_t ui_page_sedentary;   /* 久坐 */
extern const ui_page_t ui_page_settings;    /* 设置 */

/* 页面索引(与 ui_theme.h 里的 ui_page_id_t 对应) */
const ui_page_t *ui_page_get(ui_page_id_t id);

#endif
