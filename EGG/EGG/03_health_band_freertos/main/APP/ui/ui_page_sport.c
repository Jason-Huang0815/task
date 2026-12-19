/**
 ****************************************************************************************************
 * @file        ui_page_sport.c
 * @brief       页面二: 运动(对照设计图 16 右侧"运动 · 步数与目标")
 ****************************************************************************************************
 * @attention
 *  设计稿布局:
 *      左上 "今日运动", 右上角电量下面一个"目标 10,000"胶囊
 *      左侧 220 px 环形进度: 中间是步数、"步 / 10,000"、"完成 68%"
 *      右侧 2×2 四张卡片: 距离 / 热量 / 活跃 / 步频
 *      底部通栏卡片: "近 7 天步数" 柱状图, 今天用青绿并标数值
 ****************************************************************************************************
 */

#include <stdio.h>

#include "ui_theme.h"
#include "ui_page.h"

#define MARGIN      24

static lv_obj_t *s_ring = NULL;
static lv_obj_t *s_steps = NULL;
static lv_obj_t *s_ring_sub = NULL;
static lv_obj_t *s_percent = NULL;
static lv_obj_t *s_dist = NULL;
static lv_obj_t *s_kcal = NULL;
static lv_obj_t *s_active = NULL;
static lv_obj_t *s_cadence = NULL;
static lv_obj_t *s_goal_pill_label = NULL;
static lv_obj_t *s_bars[7] = {0};
static lv_obj_t *s_bar_vals[7] = {0};

/**
 * @brief   创建 2×2 里的一张统计卡片(标题 + 数值 + 单位)
 */
static void stat_card(lv_obj_t *parent, const char *title, const char *unit, lv_obj_t **value_out)
{
    lv_obj_t *card = ui_card(parent);

    lv_obj_set_size(card, ui_px(250), ui_px(92));
    lv_obj_set_style_pad_all(card, ui_px(12), 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    ui_label(card, title, ui_font_cn(), UI_COLOR_TEXT_DIM);

    lv_obj_t *row = lv_obj_create(card);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(row, ui_px(6), 0);

    *value_out = ui_label(row, "--", ui_font_num(24), UI_COLOR_TEXT);
    ui_label(row, unit, ui_font_cn(), UI_COLOR_TEXT_DIM);
}

/**
 * @brief   创建运动页面
 */
static lv_obj_t *sport_create(lv_obj_t *parent)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* 标题 */
    lv_obj_t *title = ui_label(root, "今日运动", ui_font_cn(), UI_COLOR_TEXT);
    lv_obj_set_pos(title, ui_px(MARGIN), ui_px(20));

    /* 目标胶囊(右上, 电池下面) */
    lv_obj_t *pill = ui_pill(root, "目标 10,000", UI_COLOR_SPORT, UI_COLOR_PILL_DIM,
                             ui_px(120), ui_px(32));
    lv_obj_align(pill, LV_ALIGN_TOP_RIGHT, -ui_px(MARGIN), ui_px(52));
    s_goal_pill_label = lv_obj_get_child(pill, 0);

    /* 环形进度 */
    s_ring = ui_ring(root, ui_px(220), UI_COLOR_SPORT);
    lv_obj_set_pos(s_ring, ui_px(MARGIN), ui_px(96));

    s_steps = ui_label(s_ring, "0", ui_font_num(40), UI_COLOR_TEXT);
    lv_obj_align(s_steps, LV_ALIGN_CENTER, 0, -ui_px(16));

    s_ring_sub = ui_label(s_ring, "步 / 10,000", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_align(s_ring_sub, LV_ALIGN_CENTER, 0, ui_px(18));

    s_percent = ui_label(s_ring, "完成 0%", ui_font_cn(), UI_COLOR_SPORT);
    lv_obj_align(s_percent, LV_ALIGN_CENTER, 0, ui_px(42));

    /* 右侧 2×2 卡片 */
    lv_obj_t *grid = lv_obj_create(root);
    lv_obj_set_size(grid, ui_px(512), ui_px(196));
    lv_obj_set_pos(grid, ui_px(272), ui_px(96));
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(grid, 0, 0);
    lv_obj_set_style_pad_all(grid, 0, 0);
    lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_SPACE_BETWEEN);

    stat_card(grid, "距离", "km", &s_dist);
    stat_card(grid, "热量", "kcal", &s_kcal);
    stat_card(grid, "活跃", "min", &s_active);
    stat_card(grid, "步频", "步/分", &s_cadence);

    /* 底部: 近 7 天步数 */
    lv_obj_t *chart = ui_card(root);
    lv_obj_set_size(chart, ui_px(752), ui_px(112));
    lv_obj_set_pos(chart, ui_px(MARGIN), ui_px(316));
    lv_obj_set_style_pad_all(chart, ui_px(12), 0);
    lv_obj_set_flex_flow(chart, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(chart, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    ui_label(chart, "近 7 天步数", ui_font_cn(), UI_COLOR_TEXT_DIM);

    lv_obj_t *bars = lv_obj_create(chart);
    lv_obj_set_size(bars, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(bars, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bars, 0, 0);
    lv_obj_set_style_pad_all(bars, 0, 0);
    lv_obj_clear_flag(bars, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(bars, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bars, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);

    static const char *wk[7] = {"一", "二", "三", "四", "五", "六", "日"};

    for (int i = 0; i < 7; i++)
    {
        lv_obj_t *col = lv_obj_create(bars);
        lv_obj_set_size(col, ui_px(52), LV_PCT(100));
        lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(col, 0, 0);
        lv_obj_set_style_pad_all(col, 0, 0);
        lv_obj_clear_flag(col, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(col, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        s_bar_vals[i] = ui_label(col, "", ui_font_num(14), UI_COLOR_TEXT_DIM);
        lv_obj_set_style_text_font(s_bar_vals[i], ui_font_num(14), 0);

        s_bars[i] = lv_obj_create(col);
        lv_obj_set_size(s_bars[i], ui_px(26), ui_px(6));
        lv_obj_set_style_radius(s_bars[i], ui_px(8), 0);
        lv_obj_set_style_border_width(s_bars[i], 0, 0);
        lv_obj_set_style_bg_color(s_bars[i], UI_COLOR_TRACK, 0);
        lv_obj_set_style_bg_opa(s_bars[i], LV_OPA_COVER, 0);
        lv_obj_clear_flag(s_bars[i], LV_OBJ_FLAG_SCROLLABLE);

        ui_label(col, wk[i], ui_font_cn(), UI_COLOR_TEXT_DIM);
    }

    return root;
}

/**
 * @brief   刷新运动页面
 */
static void sport_update(lv_obj_t *root, const app_data_t *d)
{
    LV_UNUSED(root);

    char buf[16];
    char goal[16];

    uint32_t g = (d->step_goal > 0) ? d->step_goal : 8000;
    uint32_t pct = (uint32_t)((uint64_t)d->steps * 100u / g);

    if (pct > 100u) pct = 100u;

    ui_ring_set(s_ring, (int32_t)((d->steps > g) ? g : d->steps), (int32_t)g);

    if (s_steps != NULL)
    {
        lv_label_set_text(s_steps, ui_fmt_thousand(d->steps, buf, sizeof(buf)));
    }

    if (s_ring_sub != NULL)
    {
        lv_label_set_text_fmt(s_ring_sub, "步 / %s", ui_fmt_thousand(g, goal, sizeof(goal)));
    }

    if (s_percent != NULL)
    {
        lv_label_set_text_fmt(s_percent, "完成 %u%%", (unsigned)pct);
    }

    if (s_goal_pill_label != NULL)
    {
        lv_label_set_text_fmt(s_goal_pill_label, "目标 %s", ui_fmt_thousand(g, goal, sizeof(goal)));
    }

    if (s_dist != NULL)
    {
        lv_label_set_text_fmt(s_dist, "%u.%u", (unsigned)(d->distance_m / 1000u),
                              (unsigned)((d->distance_m % 1000u) / 100u));
    }

    if (s_kcal != NULL)
    {
        lv_label_set_text_fmt(s_kcal, "%u", (unsigned)d->calories);
    }

    if (s_active != NULL)
    {
        lv_label_set_text_fmt(s_active, "%u", (unsigned)d->active_min);
    }

    if (s_cadence != NULL)
    {
        /* 测试数据: 用步数与活跃时长粗算一个步频, 接真实算法后由 MPU6050 提供 */
        uint32_t cad = (d->active_min > 0) ? ((d->steps / d->active_min) > 180u ? 180u : (d->steps / d->active_min)) : 0;
        lv_label_set_text_fmt(s_cadence, "%u", (unsigned)cad);
    }

    /* 近 7 天柱状图 */
    uint16_t max = 1;

    for (int i = 0; i < 7; i++)
    {
        if (d->week_steps[i] > max) max = d->week_steps[i];
    }

    lv_coord_t max_h = ui_px(44);

    for (int i = 0; i < 7; i++)
    {
        lv_coord_t h = (lv_coord_t)(((uint32_t)d->week_steps[i] * max_h) / max);

        if (h < ui_px(6)) h = ui_px(6);

        if (s_bars[i] != NULL)
        {
            lv_obj_set_height(s_bars[i], h);
            lv_obj_set_style_bg_color(s_bars[i],
                                      (i == 6) ? UI_COLOR_SPORT : UI_COLOR_TRACK, 0);
        }

        if (s_bar_vals[i] != NULL)
        {
            if (i == 6 && d->week_steps[i] >= 1000)
            {
                lv_label_set_text_fmt(s_bar_vals[i], "%u.%uk",
                                      (unsigned)(d->week_steps[i] / 1000),
                                      (unsigned)((d->week_steps[i] % 1000) / 100));
            }
            else
            {
                lv_label_set_text(s_bar_vals[i], "");
            }
        }
    }
}

/* 页面注册 */
const ui_page_t ui_page_sport =
{
    .name     = "运动",
    .create   = sport_create,
    .update   = sport_update,
    .on_enter = NULL,
    .on_leave = NULL,
};
