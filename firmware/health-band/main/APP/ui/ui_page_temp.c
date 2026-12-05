/**
 ****************************************************************************************************
 * @file        ui_page_temp.c
 * @brief       页面四: 体温(对照设计图 17 右侧"体温")
 ****************************************************************************************************
 * @attention
 *  设计稿布局:
 *      左上 "体温", 右上角绿色胶囊"正常"
 *      112 px 大号温度数字 + "℃"
 *      下方灰色 "基线 36.4 · 偏差 +0.1 · 测量部位 腕部"
 *      底部卡片: "24 小时体温趋势" 折线 + 时间轴 "00:00 ... 现在"
 *      最底部合规说明: 仅用于趋势参考, 不作医学诊断
 ****************************************************************************************************
 */

#include <stdio.h>

#include "ui_theme.h"
#include "ui_page.h"

#define MARGIN          24
#define TREND_POINTS    24

static lv_obj_t *s_temp = NULL;
static lv_obj_t *s_temp_unit = NULL;
static lv_obj_t *s_sub = NULL;
static lv_obj_t *s_pill = NULL;
static lv_obj_t *s_pill_label = NULL;
static lv_obj_t *s_line = NULL;
static lv_point_t s_points[TREND_POINTS];

/**
 * @brief   创建体温页面
 */
static lv_obj_t *temp_create(lv_obj_t *parent)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* 标题 */
    lv_obj_t *title = ui_label(root, "体温", ui_font_cn(), UI_COLOR_TEXT);
    lv_obj_set_pos(title, ui_px(MARGIN), ui_px(20));

    /* 右上胶囊: 正常 / 偏高 / 偏低 */
    s_pill = ui_pill(root, "正常", UI_COLOR_GREEN, UI_COLOR_PILL_GREEN, ui_px(100), ui_px(34));
    lv_obj_align(s_pill, LV_ALIGN_TOP_RIGHT, -ui_px(MARGIN), ui_px(52));
    s_pill_label = lv_obj_get_child(s_pill, 0);

    /* 大号温度 + 单位
     * 注意: ℃ 是符号字符, 必须用中文字库; Montserrat 里没有这个字形, 用 ui_font_num() 会是空白 */
    s_temp = ui_label(root, "--.-", ui_font_digit(), UI_COLOR_TEMP);
    lv_obj_set_pos(s_temp, ui_px(MARGIN - 4), ui_px(78));

    s_temp_unit = ui_label(root, "℃", ui_font_cn(), UI_COLOR_TEMP);

    /* 基线 / 偏差 / 部位 */
    s_sub = ui_label(root, "", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_set_pos(s_sub, ui_px(MARGIN), ui_px(224));

    /* 24 小时趋势卡片 */
    lv_obj_t *card = ui_card(root);
    lv_obj_set_size(card, ui_px(752), ui_px(146));
    lv_obj_set_pos(card, ui_px(MARGIN), ui_px(258));
    lv_obj_set_style_pad_all(card, ui_px(12), 0);

    lv_obj_t *card_title = ui_label(card, "24 小时体温趋势", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_align(card_title, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *normal = ui_label(card, "正常区间", ui_font_cn(), UI_COLOR_GREEN);
    lv_obj_align(normal, LV_ALIGN_TOP_RIGHT, 0, 0);

    s_line = lv_line_create(card);
    lv_obj_set_size(s_line, ui_px(720), ui_px(72));
    lv_obj_align(s_line, LV_ALIGN_LEFT_MID, 0, ui_px(4));
    lv_obj_set_style_line_color(s_line, UI_COLOR_TEMP, 0);
    lv_obj_set_style_line_width(s_line, 2, 0);
    lv_obj_set_style_line_rounded(s_line, true, 0);

    lv_obj_t *t0 = ui_label(card, "00:00", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_align(t0, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    lv_obj_t *t1 = ui_label(card, "现在", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_align(t1, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

    /* 合规说明 */
    lv_obj_t *note = ui_label(root, "皮肤温度经腋温校准；仅用于趋势参考，不作医学诊断",
                              ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_set_pos(note, ui_px(MARGIN), ui_px(416));

    return root;
}

/**
 * @brief   刷新体温页面
 */
static void temp_update(lv_obj_t *root, const app_data_t *d)
{
    LV_UNUSED(root);

    int16_t delta = (int16_t)(d->temp_x10 - d->temp_base_x10);
    int16_t abs_delta = (delta >= 0) ? delta : (int16_t)(-delta);

    if (s_temp != NULL)
    {
        lv_label_set_text_fmt(s_temp, "%d.%d", (int)(d->temp_x10 / 10), (int)(d->temp_x10 % 10));
        lv_obj_align_to(s_temp_unit, s_temp, LV_ALIGN_OUT_RIGHT_BOTTOM, ui_px(8), -ui_px(30));
    }

    if (s_sub != NULL)
    {
        lv_label_set_text_fmt(s_sub, "基线 %d.%d · 偏差 %s%d.%d · 测量部位 腕部",
                              (int)(d->temp_base_x10 / 10), (int)(d->temp_base_x10 % 10),
                              (delta >= 0) ? "+" : "-", (int)(abs_delta / 10), (int)(abs_delta % 10));
    }

    /* 胶囊: 按偏差判断正常 / 偏高 / 偏低 */
    if (s_pill_label != NULL)
    {
        if (delta > 5)
        {
            lv_obj_set_style_bg_color(s_pill, UI_COLOR_PILL_RED, 0);
            lv_obj_set_style_border_color(s_pill, UI_COLOR_HR, 0);
            lv_obj_set_style_text_color(s_pill_label, UI_COLOR_HR, 0);
            lv_label_set_text(s_pill_label, "偏高");
        }
        else if (delta < -5)
        {
            lv_obj_set_style_bg_color(s_pill, UI_COLOR_PILL_AMBER, 0);
            lv_obj_set_style_border_color(s_pill, UI_COLOR_TEMP, 0);
            lv_obj_set_style_text_color(s_pill_label, UI_COLOR_TEMP, 0);
            lv_label_set_text(s_pill_label, "偏低");
        }
        else
        {
            lv_obj_set_style_bg_color(s_pill, UI_COLOR_PILL_GREEN, 0);
            lv_obj_set_style_border_color(s_pill, UI_COLOR_GREEN, 0);
            lv_obj_set_style_text_color(s_pill_label, UI_COLOR_GREEN, 0);
            lv_label_set_text(s_pill_label, "正常");
        }
    }

    /* 24 小时趋势折线 */
    if (s_line != NULL)
    {
        lv_coord_t w = ui_px(720);
        lv_coord_t h = ui_px(72);

        for (int i = 0; i < TREND_POINTS; i++)
        {
            int8_t v = d->temp_trend[i];
            int32_t y = h / 2 - (int32_t)v * (h / 2) / 20;      /* ±20 映射到满高 */

            if (y < 0) y = 0;
            if (y > h - 1) y = h - 1;

            s_points[i].x = (lv_coord_t)((int32_t)w * i / (TREND_POINTS - 1));
            s_points[i].y = (lv_coord_t)y;
        }

        lv_line_set_points(s_line, s_points, TREND_POINTS);
    }
}

/* 页面注册 */
const ui_page_t ui_page_temp =
{
    .name     = "体温",
    .create   = temp_create,
    .update   = temp_update,
    .on_enter = NULL,
    .on_leave = NULL,
};
