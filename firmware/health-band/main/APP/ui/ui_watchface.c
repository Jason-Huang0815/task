/**
 ****************************************************************************************************
 * @file        ui_watchface.c
 * @brief       页面一: 表盘(对照设计图 16 左侧"表盘 · 今日概览")
 ****************************************************************************************************
 * @attention
 *  设计稿布局:
 *      左上: "周二 10 月 21 日"          右上: 100% + 电池(app 层统一绘制)
 *      大号时间 "09:41"(112 px, 左对齐)
 *      时间下方一行灰色说明
 *      三个卡片: 步数(青绿) / 心率(红) / 体温(琥珀), 每张卡片含标题、数值、单位说明
 *      左下: "USB 供电 · 电量 100%"
 ****************************************************************************************************
 */

#include "ui_theme.h"
#include "ui_page.h"

/* 页面内边距(设计稿 24 px) */
#define MARGIN      24

static lv_obj_t *s_date = NULL;
static lv_obj_t *s_time = NULL;
static lv_obj_t *s_sub = NULL;
static lv_obj_t *s_steps = NULL;
static lv_obj_t *s_steps_sub = NULL;
static lv_obj_t *s_hr = NULL;
static lv_obj_t *s_hr_sub = NULL;
static lv_obj_t *s_temp = NULL;
static lv_obj_t *s_temp_sub = NULL;

/**
 * @brief   星期数字转中文
 */
static const char *weekday_cn(uint8_t weekday)
{
    static const char *wk[7] = {"日", "一", "二", "三", "四", "五", "六"};

    return wk[weekday % 7];
}

/**
 * @brief   创建一张指标卡片(标题 / 大数值 / 单位说明)
 * @param   parent    : 父对象
 * @param   title     : 标题
 * @param   color     : 数值颜色
 * @param   value_out : 输出数值 label
 * @param   sub_out   : 输出说明 label
 * @retval  卡片对象
 */
static lv_obj_t *metric_card(lv_obj_t *parent, const char *title, lv_color_t color,
                             lv_obj_t **value_out, lv_obj_t **sub_out)
{
    lv_obj_t *card = ui_card(parent);

    lv_obj_set_size(card, ui_px(240), ui_px(150));
    lv_obj_set_style_pad_all(card, ui_px(16), 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    ui_label(card, title, ui_font_cn(), UI_COLOR_TEXT_DIM);

    *value_out = ui_label(card, "--", ui_font_num(40), color);

    *sub_out = ui_label(card, "", ui_font_cn(), UI_COLOR_TEXT_DIM);

    return card;
}

/**
 * @brief   创建表盘页面
 * @param   parent : 页面容器
 * @retval  页面根对象
 */
static lv_obj_t *watchface_create(lv_obj_t *parent)
{
    lv_obj_t *root = lv_obj_create(parent);

    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* 日期: 左上 */
    s_date = ui_label(root, "周二 10 月 21 日", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_set_pos(s_date, ui_px(MARGIN), ui_px(20));

    /* 大号时间: 左对齐, 112 px 数字字库 */
    s_time = ui_label(root, "09:41", ui_font_digit(), UI_COLOR_TEXT);
    lv_obj_set_pos(s_time, ui_px(MARGIN - 4), ui_px(46));

    /* 时间下方的说明 */
    s_sub = ui_label(root, "", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_set_pos(s_sub, ui_px(MARGIN), ui_px(186));

    /* 三个指标卡片 */
    lv_obj_t *cards = lv_obj_create(root);
    lv_obj_set_size(cards, ui_px(752), ui_px(150));
    lv_obj_set_pos(cards, ui_px(MARGIN), ui_px(236));
    lv_obj_set_style_bg_opa(cards, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cards, 0, 0);
    lv_obj_set_style_pad_all(cards, 0, 0);
    lv_obj_clear_flag(cards, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(cards, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cards, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    metric_card(cards, "步数", UI_COLOR_SPORT, &s_steps, &s_steps_sub);
    metric_card(cards, "心率", UI_COLOR_HR, &s_hr, &s_hr_sub);
    metric_card(cards, "体温", UI_COLOR_TEMP, &s_temp, &s_temp_sub);

    /* 左下角供电说明 */
    lv_obj_t *power = ui_label(root, "USB 供电 · 电量 100%", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_set_pos(power, ui_px(MARGIN), ui_px(404));

    return root;
}

/**
 * @brief   刷新表盘
 * @param   root : 页面根对象
 * @param   d    : 数据快照
 */
static void watchface_update(lv_obj_t *root, const app_data_t *d)
{
    LV_UNUSED(root);

    char buf[16];

    if (s_date != NULL)
    {
        lv_label_set_text_fmt(s_date, "周%s %u 月 %u 日",
                              weekday_cn(d->weekday), (unsigned)d->month, (unsigned)d->day);
    }

    if (s_time != NULL)
    {
        lv_label_set_text_fmt(s_time, "%02u:%02u", (unsigned)d->hour, (unsigned)d->minute);
    }

    if (s_sub != NULL)
    {
        lv_label_set_text_fmt(s_sub, "已连续活动 %u 分钟 · 久坐提醒%s",
                              (unsigned)d->active_min, d->sitting ? "已开启" : "待机");
    }

    if (s_steps != NULL)
    {
        lv_label_set_text(s_steps, ui_fmt_thousand(d->steps, buf, sizeof(buf)));
    }

    if (s_steps_sub != NULL)
    {
        char goal[16];
        lv_label_set_text_fmt(s_steps_sub, "目标 %s",
                              ui_fmt_thousand(d->step_goal, goal, sizeof(goal)));
    }

    if (s_hr != NULL)
    {
        if (d->hr_state == APP_HR_STATE_OK)
        {
            lv_label_set_text_fmt(s_hr, "%u", (unsigned)d->hr_bpm);
        }
        else
        {
            lv_label_set_text(s_hr, "--");
        }
    }

    if (s_hr_sub != NULL)
    {
        lv_label_set_text(s_hr_sub, "bpm · 静息");
    }

    if (s_temp != NULL)
    {
        lv_label_set_text_fmt(s_temp, "%d.%d", (int)(d->temp_x10 / 10), (int)(d->temp_x10 % 10));
    }

    if (s_temp_sub != NULL)
    {
        lv_label_set_text(s_temp_sub, "℃ · 正常");
    }
}

/* 页面注册 */
const ui_page_t ui_page_watchface =
{
    .name     = "表盘",
    .create   = watchface_create,
    .update   = watchface_update,
    .on_enter = NULL,
    .on_leave = NULL,
};
