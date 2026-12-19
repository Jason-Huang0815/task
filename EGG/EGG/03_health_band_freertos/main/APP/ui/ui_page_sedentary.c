/**
 ****************************************************************************************************
 * @file        ui_page_sedentary.c
 * @brief       页面五: 久坐(对照设计图 18 左侧"久坐 · 计时与提醒")
 ****************************************************************************************************
 * @attention
 *  设计稿布局:
 *      左上 "久坐管理", 右上角琥珀胶囊"提醒已开启"
 *      左侧琥珀环形进度: 中间"38 分钟", 下面"阈值 45 分钟"
 *      右侧: "距下次提醒" + 琥珀色倒计时 "07:12" + "今日久坐 3 次 · 最长 52 分钟"
 *            两个动作按钮: "立即起身"(青绿实心) / "稍后 10 分钟"(暗色)
 *      底部卡片: 本周久坐时长柱状图
 ****************************************************************************************************
 */

#include <stdio.h>

#include "ui_theme.h"
#include "ui_page.h"

#define MARGIN      24
#define SIT_BARS    7

static lv_obj_t *s_ring = NULL;
static lv_obj_t *s_minutes = NULL;
static lv_obj_t *s_threshold = NULL;
static lv_obj_t *s_countdown = NULL;
static lv_obj_t *s_today = NULL;
static lv_obj_t *s_pill_label = NULL;
static lv_obj_t *s_bars[SIT_BARS] = {0};

/* 本周久坐时长(小时)测试数据, 接记录模块后由 app_data 提供 */
static const uint16_t s_week_sit_x10[SIT_BARS] = {32, 15, 48, 21, 56, 28, 29};

/**
 * @brief   "立即起身": 久坐计时清零
 */
static void stand_up_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    app_data_set_sit(0, false);
}

/**
 * @brief   "稍后 10 分钟": 计时退回阈值前 10 分钟
 */
static void snooze_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    app_data_t d;
    app_data_snapshot(&d);

    uint16_t back = (d.sit_threshold > 10) ? (uint16_t)(d.sit_threshold - 10) : 0;
    app_data_set_sit(back, true);
}

/**
 * @brief   创建久坐页面
 */
static lv_obj_t *sedentary_create(lv_obj_t *parent)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* 标题 */
    lv_obj_t *title = ui_label(root, "久坐管理", ui_font_cn(), UI_COLOR_TEXT);
    lv_obj_set_pos(title, ui_px(MARGIN), ui_px(20));

    /* 右上胶囊 */
    lv_obj_t *pill = ui_pill(root, "提醒已开启", UI_COLOR_TEMP, UI_COLOR_PILL_AMBER,
                             ui_px(124), ui_px(34));
    lv_obj_align(pill, LV_ALIGN_TOP_RIGHT, -ui_px(MARGIN), ui_px(52));
    s_pill_label = lv_obj_get_child(pill, 0);

    /* 左侧环形进度 */
    s_ring = ui_ring(root, ui_px(220), UI_COLOR_TEMP);
    lv_obj_set_pos(s_ring, ui_px(MARGIN), ui_px(96));

    s_minutes = ui_label(s_ring, "0", ui_font_num(48), UI_COLOR_TEXT);
    lv_obj_align(s_minutes, LV_ALIGN_CENTER, 0, -ui_px(18));

    lv_obj_t *unit = ui_label(s_ring, "分钟", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_align(unit, LV_ALIGN_CENTER, 0, ui_px(16));

    s_threshold = ui_label(s_ring, "阈值 45 分钟", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_align(s_threshold, LV_ALIGN_CENTER, 0, ui_px(42));

    /* 右侧信息 */
    lv_obj_t *label_next = ui_label(root, "距下次提醒", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_set_pos(label_next, ui_px(286), ui_px(100));

    s_countdown = ui_label(root, "00:00", ui_font_num(40), UI_COLOR_TEMP);
    lv_obj_set_pos(s_countdown, ui_px(284), ui_px(128));

    s_today = ui_label(root, "", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_set_pos(s_today, ui_px(286), ui_px(184));

    /* 两个动作按钮 */
    lv_obj_t *btn_stand = ui_button(root, "立即起身", ui_px(150), ui_px(44),
                                    UI_COLOR_SPORT, stand_up_cb, NULL);
    lv_obj_set_pos(btn_stand, ui_px(284), ui_px(214));

    lv_obj_t *btn_snooze = ui_button(root, "稍后 10 分钟", ui_px(180), ui_px(44),
                                     UI_COLOR_PILL_DIM, snooze_cb, NULL);
    lv_obj_set_pos(btn_snooze, ui_px(450), ui_px(214));

    /* 底部: 本周久坐时长 */
    lv_obj_t *card = ui_card(root);
    lv_obj_set_size(card, ui_px(494), ui_px(148));
    lv_obj_set_pos(card, ui_px(282), ui_px(274));
    lv_obj_set_style_pad_all(card, ui_px(12), 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    ui_label(card, "本周久坐时长（小时）", ui_font_cn(), UI_COLOR_TEXT_DIM);

    lv_obj_t *bars = lv_obj_create(card);
    lv_obj_set_size(bars, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(bars, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bars, 0, 0);
    lv_obj_set_style_pad_all(bars, 0, 0);
    lv_obj_clear_flag(bars, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(bars, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bars, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);

    static const char *wk[SIT_BARS] = {"一", "二", "三", "四", "五", "六", "日"};

    for (int i = 0; i < SIT_BARS; i++)
    {
        lv_obj_t *col = lv_obj_create(bars);
        lv_obj_set_size(col, ui_px(46), LV_PCT(100));
        lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(col, 0, 0);
        lv_obj_set_style_pad_all(col, 0, 0);
        lv_obj_clear_flag(col, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(col, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        s_bars[i] = lv_obj_create(col);
        lv_obj_set_size(s_bars[i], ui_px(26), ui_px(8));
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
 * @brief   刷新久坐页面
 */
static void sedentary_update(lv_obj_t *root, const app_data_t *d)
{
    LV_UNUSED(root);

    uint16_t thr = (d->sit_threshold > 0) ? d->sit_threshold : 45;

    ui_ring_set(s_ring, (int32_t)((d->sit_minutes > thr) ? thr : d->sit_minutes), (int32_t)thr);

    if (s_minutes != NULL)
    {
        lv_label_set_text_fmt(s_minutes, "%u", (unsigned)d->sit_minutes);
    }

    if (s_threshold != NULL)
    {
        lv_label_set_text_fmt(s_threshold, "阈值 %u 分钟", (unsigned)thr);
    }

    /* 倒计时: 剩余分钟 + 按当前秒数补一个秒位, 显示成 mm:ss */
    if (s_countdown != NULL)
    {
        if (!d->sitting)
        {
            lv_label_set_text(s_countdown, "已清零");
            lv_obj_set_style_text_color(s_countdown, UI_COLOR_SPORT, 0);
        }
        else
        {
            uint16_t mm = d->sit_left_min;
            uint16_t ss = (uint16_t)((60u - (d->second % 60u)) % 60u);

            lv_label_set_text_fmt(s_countdown, "%02u:%02u", (unsigned)mm, (unsigned)ss);
            lv_obj_set_style_text_color(s_countdown, (mm == 0) ? UI_COLOR_HR : UI_COLOR_TEMP, 0);
        }
    }

    if (s_today != NULL)
    {
        if (d->sitting)
        {
            lv_label_set_text_fmt(s_today, "今日久坐 %u 次 · 本次已 %u 分钟",
                                  (unsigned)(d->sit_minutes / 15u) + 1u, (unsigned)d->sit_minutes);
        }
        else
        {
            lv_label_set_text(s_today, "状态良好 · 保持每小时起身一次");
        }
    }

    if (s_pill_label != NULL)
    {
        lv_label_set_text(s_pill_label, d->sitting ? "提醒已开启" : "计时已暂停");
    }

    /* 本周久坐柱状图 */
    uint16_t max = 1;

    for (int i = 0; i < SIT_BARS; i++)
    {
        if (s_week_sit_x10[i] > max) max = s_week_sit_x10[i];
    }

    lv_coord_t max_h = ui_px(56);

    for (int i = 0; i < SIT_BARS; i++)
    {
        lv_coord_t h = (lv_coord_t)(((uint32_t)s_week_sit_x10[i] * max_h) / max);

        if (h < ui_px(8)) h = ui_px(8);

        if (s_bars[i] != NULL)
        {
            lv_obj_set_height(s_bars[i], h);
            lv_obj_set_style_bg_color(s_bars[i],
                                      (i == 6) ? UI_COLOR_TEMP : UI_COLOR_TRACK, 0);
        }
    }
}

/* 页面注册 */
const ui_page_t ui_page_sedentary =
{
    .name     = "久坐",
    .create   = sedentary_create,
    .update   = sedentary_update,
    .on_enter = NULL,
    .on_leave = NULL,
};
