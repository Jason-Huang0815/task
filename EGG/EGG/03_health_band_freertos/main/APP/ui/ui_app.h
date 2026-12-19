/**
 ****************************************************************************************************
 * @file        ui_app.h
 * @brief       界面框架: 状态栏 + 六个页面 + 底部页点 + 页面切换 + 刷新调度
 ****************************************************************************************************
 */

#ifndef __UI_APP_H
#define __UI_APP_H

#include "lvgl.h"
#include "ui_theme.h"

/* 创建整个手环界面(必须在 lv_init / 显示与触摸初始化之后调用, 且只在 ui 任务里调用) */
void ui_app_start(void);

/* 久坐提醒: 核 0 置位 APP_EVT_SIT_ALERT 后, ui 任务调用它立即弹窗 */
void ui_app_on_sit_alert(void);

/* 切到指定页面; anim = true 时带 150 ms 滑动动画 */
void ui_app_goto(ui_page_id_t id, bool anim);

void ui_app_next(void);                 /* 下一页面(环形) */
void ui_app_prev(void);                 /* 上一页面(环形) */
int  ui_app_current(void);              /* 当前页面索引 */

#endif
