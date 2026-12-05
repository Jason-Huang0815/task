/**
 ****************************************************************************************************
 * @file        ui_theme.h
 * @brief       手环界面主题: 配色、字体、缩放、通用控件封装
 * @note        严格对着课程设计图 16 / 17 / 18 的设计稿实现:
 *              深色底 #0B1220, 卡片 #152238, 三种强调色(青绿/红/琥珀), 圆角 16, 1px 描边 #243350
 ****************************************************************************************************
 */

#ifndef __UI_THEME_H
#define __UI_THEME_H

#include <stddef.h>

#include "lvgl.h"

/* 图片资源(由 tools/gen_heart_img.py 生成) */
LV_IMG_DECLARE(img_heart);

/*====================================================================================
 *  配色(语义化)
 *==================================================================================*/
#define UI_COLOR_BG             lv_color_hex(0x0B1220)      /* 页面背景 */
#define UI_COLOR_CARD           lv_color_hex(0x152238)      /* 卡片背景 */
#define UI_COLOR_BORDER         lv_color_hex(0x243350)      /* 卡片/分隔线 */
#define UI_COLOR_TEXT           lv_color_hex(0xF8FAFC)      /* 主文字 */
#define UI_COLOR_TEXT_DIM       lv_color_hex(0x94A3B8)      /* 次要文字 */
#define UI_COLOR_SPORT          lv_color_hex(0x2DD4BF)      /* 青绿: 运动/正向 */
#define UI_COLOR_HR             lv_color_hex(0xFF5A6E)      /* 红色: 心率/警告 */
#define UI_COLOR_TEMP           lv_color_hex(0xFBBF24)      /* 琥珀: 体温/久坐 */
#define UI_COLOR_CYAN           lv_color_hex(0x38BDF8)      /* 天蓝: 血氧 */
#define UI_COLOR_GREEN          lv_color_hex(0x34D399)      /* 绿色: 电量/正常 */
#define UI_COLOR_TRACK          lv_color_hex(0x1E2A3D)      /* 环形底槽 */
#define UI_COLOR_PILL_DIM       lv_color_hex(0x172033)      /* 中性胶囊底 */
#define UI_COLOR_PILL_GREEN     lv_color_hex(0x11291F)      /* 绿色胶囊底 */
#define UI_COLOR_PILL_AMBER     lv_color_hex(0x2A2410)      /* 琥珀胶囊底 */
#define UI_COLOR_PILL_RED       lv_color_hex(0x2A1319)      /* 红色胶囊底 */
#define UI_COLOR_MASK           lv_color_hex(0x000000)      /* 弹窗遮罩 */

/*====================================================================================
 *  布局基准: 全部按 800×480 出图, 运行时按实际屏幕等比缩放
 *==================================================================================*/
#define UI_DESIGN_W             800
#define UI_DESIGN_H             480

/* 页面索引, 顺序即左右滑动顺序(环形) */
typedef enum
{
    UI_PAGE_WATCHFACE = 0,      /* 表盘 */
    UI_PAGE_SPORT,              /* 运动 */
    UI_PAGE_HR,                 /* 心率血氧 */
    UI_PAGE_TEMP,               /* 体温 */
    UI_PAGE_SEDENTARY,          /* 久坐 */
    UI_PAGE_SETTINGS,           /* 设置 */
    UI_PAGE_COUNT
} ui_page_id_t;

/*====================================================================================
 *  接口
 *==================================================================================*/

void ui_theme_init(lv_coord_t hor_res, lv_coord_t ver_res);     /* 根据实际屏幕算缩放比 */
lv_coord_t ui_px(int design_px);                                /* 设计尺寸 -> 实际像素 */
lv_coord_t ui_screen_w(void);                                   /* 实际屏幕宽度 */
lv_coord_t ui_screen_h(void);                                   /* 实际屏幕高度 */
float ui_scale_factor(void);                                    /* 当前缩放比(1.0 = 800×480) */

const lv_font_t *ui_font_cn(void);                              /* 中文字体 */
const lv_font_t *ui_font_num(int design_px);                    /* 数字/英文, 取最接近的可用字号 */
const lv_font_t *ui_font_digit(void);                           /* 大号数字(112 px / 小屏 64 px) */

void ui_style_screen(lv_obj_t *scr);                            /* 页面背景样式 */
lv_obj_t *ui_card(lv_obj_t *parent);                            /* 卡片(圆角 16 + 1px 描边) */
lv_obj_t *ui_label(lv_obj_t *parent, const char *txt,
                   const lv_font_t *font, lv_color_t color);    /* 文本 */
lv_obj_t *ui_button(lv_obj_t *parent, const char *txt,
                    lv_coord_t w, lv_coord_t h,
                    lv_color_t bg, lv_event_cb_t cb, void *user);   /* 按钮 */
lv_obj_t *ui_pill(lv_obj_t *parent, const char *txt,
                  lv_color_t fg, lv_color_t bg,
                  lv_coord_t w, lv_coord_t h);                  /* 胶囊标签(可点) */
lv_obj_t *ui_ring(lv_obj_t *parent, lv_coord_t size, lv_color_t color);   /* 环形进度 */
void ui_ring_set(lv_obj_t *ring, int32_t value, int32_t max);             /* 设置环形进度 */
const char *ui_fmt_thousand(uint32_t v, char *buf, size_t buf_size);      /* 12345 -> "12,345" */

#endif
