/**
 ****************************************************************************************************
 * @file        ui_page_settings.c
 * @brief       页面六: 设置(对照设计图 18 右侧"设置")
 ****************************************************************************************************
 * @attention
 *  设计稿布局:
 *      左上 "‹ 设置"(带返回箭头), 右上角电量
 *      一行一项的扁平列表(每行下面一条 1px 分隔线):
 *          亮度          [滑块]      80%
 *          久坐提醒      [45 分钟]   (点数值在 30/45/60 之间切换)
 *          震动强度      [滑块]      60%
 *          抬腕亮屏      [开关]
 *          历史数据同步  [每 5 分钟]  (点数值在 5/15/30 之间切换)
 *          关于          v1.0
 *          恢复出厂设置  [清除]
 *      底部灰色提示: 长按按键 2 秒可熄屏，抬腕亮屏
 *
 *  震动强度这一行是"闭环"的: 拖动滑块 → 写数据层 → 立刻按新强度驱动马达振一下,
 *  强度越大震感越明显, 不用看百分比也能判断档位。马达驱动见 BSP/VIB/vib.c。
 ****************************************************************************************************
 */

#include <stdio.h>

#include "ui_theme.h"
#include "ui_page.h"
#include "ui_popup.h"
#include "vib.h"

#define MARGIN      24
#define ROW_H       48
#define ROW_Y0      70
#define ROW_W       752

/* 每次改强度时的反馈振动时长(ms)。
 * 80 ms 对转子马达偏短: ERM 从静止到转起来本身就要 50~100 ms, 太短只会"抖一下"甚至完全没感觉,
 * 现场很容易误判成"没反应"。150 ms 是"短促但明确"的甜点值。
 * 拖动过程中脉冲会不断被续期, 所以这个值只影响"点一下"的单次手感。 */
#define VIB_FEEDBACK_MS     150

static lv_obj_t *s_bright_slider = NULL;
static lv_obj_t *s_bright_val = NULL;
static lv_obj_t *s_vib_slider = NULL;
static lv_obj_t *s_vib_val = NULL;
static lv_obj_t *s_wrist_switch = NULL;
static lv_obj_t *s_thr_value = NULL;
static lv_obj_t *s_sync_value = NULL;
static bool s_updating = false;

/**
 * @brief   创建一行设置项(标题在左, 右侧放控件)
 * @param   parent : 页面根对象
 * @param   title  : 行标题
 * @param   y      : 行位置(设计像素)
 * @retval  行容器
 */
static lv_obj_t *setting_row(lv_obj_t *parent, const char *title, int y)
{
    lv_obj_t *row = lv_obj_create(parent);

    lv_obj_set_size(row, ui_px(ROW_W), ui_px(ROW_H));
    lv_obj_set_pos(row, ui_px(MARGIN), ui_px(y));
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, UI_COLOR_BORDER, 0);
    lv_obj_set_style_radius(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    ui_label(row, title, ui_font_cn(), UI_COLOR_TEXT);

    /* 右侧控件容器
     * 高度刻意给成"整行高减 2"(行本身带 1 px 下边框, 再留 1 px 余量)而不是 LV_SIZE_CONTENT:
     * lv_indev_search_obj() 只有在"触点落在父对象 coords 内"时才会往下找子对象,
     * 而滑块的 lv_obj_set_ext_click_area() 会把命中区扩到 46 px(远超本容器的内容高度)。
     * 容器若只有内容那么高, 扩出来的那圈就永远收不到按压 —— 会漏到行上。
     * 拉满整行高之后, 46 px 的命中区才真正可用, 外观完全不变(子对象本来就是居中对齐)。 */
    lv_obj_t *right = lv_obj_create(row);
    lv_obj_set_size(right, LV_SIZE_CONTENT, ui_px(ROW_H - 2));
    lv_obj_set_style_bg_opa(right, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(right, 0, 0);
    lv_obj_set_style_pad_all(right, 0, 0);
    lv_obj_clear_flag(right, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(right, ui_px(10), 0);

    return right;
}

/**
 * @brief   创建一个可点击的数值胶囊(点击后在几个取值间切换)
 */
static lv_obj_t *value_chip(lv_obj_t *parent, const char *txt, lv_event_cb_t cb)
{
    lv_obj_t *chip = ui_pill(parent, txt, UI_COLOR_TEXT, UI_COLOR_PILL_DIM,
                             ui_px(104), ui_px(32));
    lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(chip, cb, LV_EVENT_CLICKED, NULL);

    return chip;
}

/**
 * @brief   把滑块的"可点区域"上下扩大到接近整行高度
 * @param   slider : 滑块对象
 * @note    设计稿的滑块只有 6 px 高(好看, 但手指按不准)。手指接触面积约 40 px,
 *          所以实际上大部分按压都落在滑块所在的那一行上, 而不是滑块本身 ——
 *          这正是"想拖滑块却翻了一页"的根源。
 *
 *          lv_obj_set_ext_click_area() 只扩大命中测试的范围, **不改变外观和布局**,
 *          是最干净的做法。上下各扩 20 px 后有效高度 46 px, 与 48 px 的行高基本重合。
 */
static void slider_enlarge_hit(lv_obj_t *slider)
{
    lv_obj_set_ext_click_area(slider, ui_px(20));
}

/*==============================================================================
 *  事件回调
 *============================================================================*/

static void bright_slider_cb(lv_event_t *e)
{
    if (s_updating) return;

    app_data_set_brightness((uint8_t)lv_slider_get_value(lv_event_get_target(e)));
}

/**
 * @brief   震动强度滑块: 存值 + 按新强度立刻振一下
 * @note    这就是"强度反馈": 拖到 20% 只是轻轻一震, 拖到 100% 是明显的强震,
 *          不用看数字也能知道当前档位。
 *
 *          vib_pulse() 是非阻塞的(内部靠 esp_timer 到点停), 所以拖动过程中
 *          每来一次 VALUE_CHANGED 都会用新强度重新计时 —— 手一直按着不动时
 *          表现为持续振动, 强度跟着手指走, 松手后 VIB_FEEDBACK_MS 内自动停。
 *
 *          s_updating 是"程序化刷新"的保护位: settings_update() 每 200 ms 会把
 *          数据层里的值回写到滑块, 那也会触发 VALUE_CHANGED, 不加这个判断的话
 *          停在设置页会一直嗡嗡响。
 */
static void vib_slider_cb(lv_event_t *e)
{
    if (s_updating) return;

    uint8_t level = (uint8_t)lv_slider_get_value(lv_event_get_target(e));

    app_data_set_vib_level(level);

    vib_pulse(level, VIB_FEEDBACK_MS);
}

static void wrist_switch_cb(lv_event_t *e)
{
    if (s_updating) return;

    app_data_set_wrist_on(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

/**
 * @brief   点"45 分钟": 30 -> 45 -> 60 循环
 */
static void threshold_click_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    app_data_t d;
    app_data_snapshot(&d);

    uint16_t next = 30;

    if (d.sit_threshold_cfg == 30)      next = 45;
    else if (d.sit_threshold_cfg == 45) next = 60;

    app_data_set_sit_threshold(next);
}

/**
 * @brief   点"每 5 分钟": 5 -> 15 -> 30 循环
 */
static void sync_click_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    app_data_t d;
    app_data_snapshot(&d);

    uint16_t next = 5;

    if (d.sync_interval_min == 5)       next = 15;
    else if (d.sync_interval_min == 15) next = 30;

    app_data_set_sync_interval(next);
}

/**
 * @brief   恢复出厂确认后的动作
 */
static void factory_reset_action(void)
{
    app_data_factory_reset();
}

/**
 * @brief   点"清除": 二次确认
 */
static void factory_click_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    ui_popup_confirm("恢复出厂设置",
                     "将清除亮度、久坐阈值等所有设置\n确定要恢复吗?",
                     "确定清除", factory_reset_action);
}

/*==============================================================================
 *  创建与刷新
 *============================================================================*/

/**
 * @brief   创建设置页面
 */
static lv_obj_t *settings_create(lv_obj_t *parent)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* 返回箭头 + 标题 */
    lv_obj_t *back = ui_label(root, LV_SYMBOL_LEFT, ui_font_num(20), UI_COLOR_TEXT);
    lv_obj_set_pos(back, ui_px(MARGIN), ui_px(20));

    lv_obj_t *title = ui_label(root, "设置", ui_font_cn(), UI_COLOR_TEXT);
    lv_obj_set_pos(title, ui_px(MARGIN + 24), ui_px(20));

    /* 1. 亮度 */
    lv_obj_t *r1 = setting_row(root, "亮度", ROW_Y0);

    s_bright_val = ui_label(r1, "80%", ui_font_num(16), UI_COLOR_TEXT_DIM);
    s_bright_slider = lv_slider_create(r1);
    lv_obj_set_width(s_bright_slider, ui_px(200));
    lv_obj_set_height(s_bright_slider, ui_px(6));
    lv_slider_set_range(s_bright_slider, 10, 100);
    lv_obj_set_style_bg_color(s_bright_slider, UI_COLOR_SPORT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_bright_slider, UI_COLOR_TRACK, LV_PART_MAIN);
    lv_obj_add_event_cb(s_bright_slider, bright_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    slider_enlarge_hit(s_bright_slider);

    /* 2. 久坐提醒阈值 */
    lv_obj_t *r2 = setting_row(root, "久坐提醒", ROW_Y0 + ROW_H);
    lv_obj_t *thr_chip = value_chip(r2, "45 分钟", threshold_click_cb);
    s_thr_value = lv_obj_get_child(thr_chip, 0);

    /* 3. 震动强度 */
    lv_obj_t *r3 = setting_row(root, "震动强度", ROW_Y0 + ROW_H * 2);

    ui_label(r3, "弱", ui_font_cn(), UI_COLOR_TEXT_DIM);
    s_vib_slider = lv_slider_create(r3);
    lv_obj_set_width(s_vib_slider, ui_px(180));
    lv_obj_set_height(s_vib_slider, ui_px(6));
    lv_slider_set_range(s_vib_slider, 0, 100);
    lv_obj_set_style_bg_color(s_vib_slider, UI_COLOR_TEMP, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_vib_slider, UI_COLOR_TRACK, LV_PART_MAIN);
    lv_obj_add_event_cb(s_vib_slider, vib_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    slider_enlarge_hit(s_vib_slider);
    s_vib_val = ui_label(r3, "强", ui_font_cn(), UI_COLOR_TEXT_DIM);

    /* 4. 抬腕亮屏 */
    lv_obj_t *r4 = setting_row(root, "抬腕亮屏", ROW_Y0 + ROW_H * 3);

    s_wrist_switch = lv_switch_create(r4);
    lv_obj_set_size(s_wrist_switch, ui_px(60), ui_px(32));
    lv_obj_set_style_bg_color(s_wrist_switch, UI_COLOR_SPORT, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_wrist_switch, wrist_switch_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_set_ext_click_area(s_wrist_switch, ui_px(10));

    /* 5. 历史数据同步 */
    lv_obj_t *r5 = setting_row(root, "历史数据同步", ROW_Y0 + ROW_H * 4);
    lv_obj_t *sync_chip = value_chip(r5, "每 5 分钟", sync_click_cb);
    s_sync_value = lv_obj_get_child(sync_chip, 0);

    /* 6. 关于 */
    lv_obj_t *r6 = setting_row(root, "关于", ROW_Y0 + ROW_H * 5);
    ui_label(r6, "v1.0", ui_font_cn(), UI_COLOR_TEXT_DIM);

    /* 7. 恢复出厂设置 */
    lv_obj_t *r7 = setting_row(root, "恢复出厂设置", ROW_Y0 + ROW_H * 6);
    lv_obj_t *btn = ui_button(r7, "清除", ui_px(96), ui_px(32), UI_COLOR_PILL_RED, factory_click_cb, NULL);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_set_style_border_color(btn, UI_COLOR_HR, 0);

    /* 底部提示 */
    lv_obj_t *hint = ui_label(root, "长按按键 2 秒可熄屏，抬腕亮屏",
                              ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_set_pos(hint, ui_px(MARGIN), ui_px(ROW_Y0 + ROW_H * 7 + 6));

    return root;
}

/**
 * @brief   刷新设置页面
 */
static void settings_update(lv_obj_t *root, const app_data_t *d)
{
    LV_UNUSED(root);

    s_updating = true;

    if (s_bright_slider != NULL && lv_slider_get_value(s_bright_slider) != (int32_t)d->brightness)
    {
        lv_slider_set_value(s_bright_slider, d->brightness, LV_ANIM_OFF);
    }

    if (s_bright_val != NULL)
    {
        lv_label_set_text_fmt(s_bright_val, "%u%%", (unsigned)d->brightness);
    }

    if (s_vib_slider != NULL && lv_slider_get_value(s_vib_slider) != (int32_t)d->vib_level)
    {
        lv_slider_set_value(s_vib_slider, d->vib_level, LV_ANIM_OFF);
    }

    if (s_vib_val != NULL)
    {
        lv_label_set_text_fmt(s_vib_val, "%u%%", (unsigned)d->vib_level);
    }

    if (s_wrist_switch != NULL &&
        (lv_obj_has_state(s_wrist_switch, LV_STATE_CHECKED) != d->wrist_on))
    {
        if (d->wrist_on) lv_obj_add_state(s_wrist_switch, LV_STATE_CHECKED);
        else             lv_obj_clear_state(s_wrist_switch, LV_STATE_CHECKED);
    }

    if (s_thr_value != NULL)
    {
        lv_label_set_text_fmt(s_thr_value, "%u 分钟", (unsigned)d->sit_threshold_cfg);
    }

    if (s_sync_value != NULL)
    {
        lv_label_set_text_fmt(s_sync_value, "每 %u 分钟", (unsigned)d->sync_interval_min);
    }

    s_updating = false;
}

/**
 * @brief   离开设置页: 兜底停一次振动
 * @note    正常情况脉冲 80 ms 就自己停了; 但万一手指在滑块上一直按着又直接滑页离开,
 *          这里能保证不会留下一个"永远在振"的状态。
 */
static void settings_leave(lv_obj_t *root)
{
    LV_UNUSED(root);

    vib_stop();
}

/* 页面注册 */
const ui_page_t ui_page_settings =
{
    .name     = "设置",
    .create   = settings_create,
    .update   = settings_update,
    .on_enter = NULL,
    .on_leave = settings_leave,
};
