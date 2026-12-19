/**
 ****************************************************************************************************
 * @file        ui_popup.h
 * @brief       弹窗层(L2): 久坐提醒、二次确认
 ****************************************************************************************************
 * @attention
 *
 *  按课程设计表 3-5 的层级规则:
 *      L2 弹窗: 遮罩 60% 黑; 仅保留 1~2 个动作; 超时自动处理
 *  弹窗挂在 lv_layer_top() 上, 盖住所有页面; 弹窗未处理时不允许切页
 *  (由 ui_app.c 通过 ui_popup_is_open() 判断)。
 *
 ****************************************************************************************************
 */

#ifndef __UI_POPUP_H
#define __UI_POPUP_H

#include "lvgl.h"

/* 弹窗按钮的动作回调 */
typedef void (*ui_popup_action_cb_t)(void);

/* 久坐提醒: 已坐 minutes 分钟, 阈值 threshold 分钟, 60 秒无操作自动"稍后" */
void ui_popup_sedentary(uint16_t minutes, uint16_t threshold);

/* 二次确认框(例如恢复出厂设置) */
void ui_popup_confirm(const char *title, const char *msg,
                      const char *ok_txt, ui_popup_action_cb_t on_ok);

/* 是否有弹窗打开 */
bool ui_popup_is_open(void);

/* 关闭当前弹窗(不触发回调) */
void ui_popup_close(void);

#endif
