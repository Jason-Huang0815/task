/**
 ****************************************************************************************************
 * @file        ui_popup.c
 * @brief       弹窗层: 久坐提醒 / 二次确认(对照设计图 18 中间的"提醒弹窗")
 ****************************************************************************************************
 * @attention
 *  设计稿:
 *      60% 黑遮罩; 卡片圆角 24、2 px 琥珀描边、深琥珀底;
 *      标题"久坐提醒"(琥珀) + "已连续坐 45 分钟" + 一句建议 + 震动说明;
 *      只保留两个动作:"已起身"(青绿实心) / "稍后 10 分钟"(暗色);
 *      底部小字"60 秒无操作将自动稍后"。
 ****************************************************************************************************
 */

#include "ui_popup.h"

#include "ui_theme.h"
#include "app_data.h"

static lv_obj_t *s_mask = NULL;
static lv_obj_t *s_msg_label = NULL;
static lv_obj_t *s_footer = NULL;
static lv_timer_t *s_timeout_timer = NULL;
static uint16_t s_countdown = 0;
static uint16_t s_sit_minutes = 0;
static uint16_t s_sit_threshold = 45;
static ui_popup_action_cb_t s_timeout_action = NULL;

static void popup_mask_delete_cb(lv_event_t *e);
static void popup_timeout_cb(lv_timer_t *t);
static void popup_ok_event_cb(lv_event_t *e);
static void popup_cancel_event_cb(lv_event_t *e);
static void popup_stand_up_event_cb(lv_event_t *e);
static void popup_snooze_event_cb(lv_event_t *e);
static void popup_snooze_action(void);

/**
 * @brief   遮罩被删除时清空句柄
 */
static void popup_mask_delete_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    s_mask = NULL;
    s_msg_label = NULL;
    s_footer = NULL;
}

/**
 * @brief   是否有弹窗
 */
bool ui_popup_is_open(void)
{
    return (s_mask != NULL);
}

/**
 * @brief   关闭弹窗(异步删除, 不触发按钮动作)
 */
void ui_popup_close(void)
{
    if (s_timeout_timer != NULL)
    {
        lv_timer_del(s_timeout_timer);
        s_timeout_timer = NULL;
    }

    s_timeout_action = NULL;

    if (s_mask != NULL)
    {
        lv_obj_del_async(s_mask);
        s_mask = NULL;
        s_msg_label = NULL;
        s_footer = NULL;
    }
}

/**
 * @brief   创建弹窗骨架: 全屏遮罩 + 居中卡片
 * @note    遮罩默认带 CLICKABLE, 会把落在上面的触摸全部吃掉 -> 模态
 * @param   border_color : 卡片描边颜色(久坐=琥珀, 确认=红)
 * @param   card_bg      : 卡片底色
 * @retval  卡片对象
 */
static lv_obj_t *popup_create_base(lv_color_t border_color, lv_color_t card_bg)
{
    ui_popup_close();

    s_mask = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_mask, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_mask, UI_COLOR_MASK, 0);
    lv_obj_set_style_bg_opa(s_mask, LV_OPA_60, 0);
    lv_obj_set_style_border_width(s_mask, 0, 0);
    lv_obj_set_style_radius(s_mask, 0, 0);
    lv_obj_set_style_pad_all(s_mask, 0, 0);
    lv_obj_clear_flag(s_mask, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_mask, popup_mask_delete_cb, LV_EVENT_DELETE, NULL);

    lv_obj_t *card = lv_obj_create(s_mask);
    lv_obj_set_size(card, ui_px(620), LV_SIZE_CONTENT);
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, card_bg, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, ui_px(24), 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_border_color(card, border_color, 0);
    lv_obj_set_style_pad_all(card, ui_px(22), 0);
    lv_obj_set_style_pad_row(card, ui_px(10), 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_fade_in(card, 120, 0);

    return card;
}

/*==============================================================================
 *  久坐提醒
 *============================================================================*/

/**
 * @brief   超时回调: 每秒刷新倒计时, 到 0 自动执行"稍后"
 */
static void popup_timeout_cb(lv_timer_t *t)
{
    LV_UNUSED(t);

    if (s_countdown > 0) s_countdown--;

    if ((s_footer != NULL) && lv_obj_is_valid(s_footer))
    {
        lv_label_set_text_fmt(s_footer, "%u 秒无操作将自动稍后", (unsigned)s_countdown);
    }

    if (s_countdown == 0)
    {
        ui_popup_action_cb_t action = s_timeout_action;

        ui_popup_close();

        if (action != NULL) action();
    }
}

/**
 * @brief   "稍后 10 分钟"的实际动作
 */
static void popup_snooze_action(void)
{
    uint16_t back = (s_sit_threshold > 10) ? (uint16_t)(s_sit_threshold - 10) : 0;

    app_data_set_sit(back, true);
}

/**
 * @brief   "已起身"
 */
static void popup_stand_up_event_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    ui_popup_close();
    app_data_set_sit(0, false);
}

/**
 * @brief   "稍后 10 分钟"
 */
static void popup_snooze_event_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    ui_popup_close();
    popup_snooze_action();
}

/**
 * @brief   弹出久坐提醒
 * @param   minutes   : 已坐分钟
 * @param   threshold : 提醒阈值
 */
void ui_popup_sedentary(uint16_t minutes, uint16_t threshold)
{
    s_sit_minutes = minutes;
    s_sit_threshold = (threshold > 0) ? threshold : 45;

    lv_obj_t *card = popup_create_base(UI_COLOR_TEMP, UI_COLOR_PILL_AMBER);

    /* 标题 */
    lv_obj_t *title = ui_label(card, "久坐提醒", ui_font_cn(), UI_COLOR_TEMP);
    lv_obj_set_style_text_letter_space(title, 2, 0);

    /* 已坐时长 */
    lv_obj_t *line1 = ui_label(card, "", ui_font_cn(), UI_COLOR_TEXT);
    lv_label_set_text_fmt(line1, "已连续坐 %u 分钟", (unsigned)s_sit_minutes);

    /* 建议 */
    ui_label(card, "起来走 2 分钟，活动一下肩颈", ui_font_cn(), UI_COLOR_TEXT_DIM);

    /* 震动说明 */
    s_msg_label = ui_label(card, "震动提醒 2 秒 × 3", ui_font_cn(), UI_COLOR_TEXT_DIM);

    /* 两个动作 */
    lv_obj_t *row = lv_obj_create(card);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, ui_px(8), 0);
    lv_obj_set_style_pad_top(row, ui_px(10), 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, ui_px(16), 0);

    ui_button(row, "已起身", ui_px(180), ui_px(48), UI_COLOR_SPORT, popup_stand_up_event_cb, NULL);
    ui_button(row, "稍后 10 分钟", ui_px(200), ui_px(48), UI_COLOR_CARD, popup_snooze_event_cb, NULL);

    /* 底部倒计时 */
    s_footer = ui_label(card, "60 秒无操作将自动稍后", ui_font_cn(), UI_COLOR_TEXT_DIM);

    s_countdown = 60;
    s_timeout_action = popup_snooze_action;
    s_timeout_timer = lv_timer_create(popup_timeout_cb, 1000, NULL);
}

/*==============================================================================
 *  二次确认
 *============================================================================*/

/**
 * @brief   确认按钮
 */
static void popup_ok_event_cb(lv_event_t *e)
{
    ui_popup_action_cb_t action = (ui_popup_action_cb_t)lv_event_get_user_data(e);

    ui_popup_close();

    if (action != NULL) action();
}

/**
 * @brief   取消按钮
 */
static void popup_cancel_event_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    ui_popup_close();
}

/**
 * @brief   弹出二次确认框
 * @param   title  : 标题
 * @param   msg    : 说明
 * @param   ok_txt : 确认按钮文字
 * @param   on_ok  : 确认后的动作
 */
void ui_popup_confirm(const char *title, const char *msg,
                      const char *ok_txt, ui_popup_action_cb_t on_ok)
{
    lv_obj_t *card = popup_create_base(UI_COLOR_BORDER, UI_COLOR_CARD);

    lv_obj_t *title_label = ui_label(card, title, ui_font_cn(), UI_COLOR_TEXT);
    lv_obj_set_style_text_align(title_label, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *msg_label = ui_label(card, msg, ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_set_width(msg_label, LV_PCT(100));
    lv_label_set_long_mode(msg_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(msg_label, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *row = lv_obj_create(card);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, ui_px(8), 0);
    lv_obj_set_style_pad_top(row, ui_px(12), 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, ui_px(16), 0);

    ui_button(row, "取消", ui_px(160), ui_px(48), UI_COLOR_PILL_DIM, popup_cancel_event_cb, NULL);
    ui_button(row, ok_txt, ui_px(180), ui_px(48), UI_COLOR_HR, popup_ok_event_cb, (void *)on_ok);
}
