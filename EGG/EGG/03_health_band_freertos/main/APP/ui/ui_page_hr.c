/**
 ****************************************************************************************************
 * @file        ui_page_hr.c
 * @brief       页面三: 心率血氧(对照设计图 17 左侧"心率 / 血氧")
 ****************************************************************************************************
 * @attention
 *  设计稿布局:
 *      左上 "心率与血氧", 右上角一个红色胶囊("测量中 00:06" / "立即测量", 点它开始或取消)
 *      红色小桃心 + 112 px 大号心率数字 + "bpm"
 *      下方灰色 "静息 62 · 最高 128"
 *      右侧卡片: 血氧饱和度 + 大数字 + 小环形表 + "SpO2 · 正常范围 95 - 100%"
 *      底部卡片: PPG 原始波形 + 信号质量说明
 ****************************************************************************************************
 */

#include <math.h>
#include <stdio.h>

#include "ui_theme.h"
#include "ui_page.h"
#include "app_ipc.h"

#define MARGIN          24
#define HR_WAVE_POINTS  60

static lv_obj_t *s_bpm = NULL;
static lv_obj_t *s_bpm_unit = NULL;
static lv_obj_t *s_hr_sub = NULL;
static lv_obj_t *s_pill = NULL;
static lv_obj_t *s_pill_label = NULL;
static lv_obj_t *s_spo2 = NULL;
static lv_obj_t *s_spo2_unit = NULL;
static lv_obj_t *s_spo2_ring = NULL;
static lv_obj_t *s_quality = NULL;
static lv_obj_t *s_wave = NULL;
static lv_point_t s_points[HR_WAVE_POINTS];
static float s_phase = 0.0f;

/**
 * @brief   胶囊点击: 未测量时开始, 测量中则取消
 * @note    界面在核 1, 测量流程在核 0 的 sys 任务里:
 *          先在本地把状态置成"测量中"让胶囊立刻变成倒计时,
 *          再通过命令队列把真正的动作交给核 0(跨核通信, 不共享变量)。
 */
static void pill_click_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    if (app_data_hr_measuring())
    {
        app_data_cancel_hr_measure();
        app_cmd_post(APP_CMD_HR_CANCEL, 0, 0);
    }
    else
    {
        app_data_request_hr_measure();
        app_cmd_post(APP_CMD_HR_START, 0, 0);
    }
}

/**
 * @brief   创建心率血氧页面
 */
static lv_obj_t *hr_create(lv_obj_t *parent)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* 标题 */
    lv_obj_t *title = ui_label(root, "心率与血氧", ui_font_cn(), UI_COLOR_TEXT);
    lv_obj_set_pos(title, ui_px(MARGIN), ui_px(20));

    /* 右上角胶囊: 点它开始/取消测量 */
    s_pill = ui_pill(root, "立即测量", UI_COLOR_HR, UI_COLOR_PILL_RED, ui_px(150), ui_px(34));
    lv_obj_align(s_pill, LV_ALIGN_TOP_RIGHT, -ui_px(MARGIN), ui_px(50));
    lv_obj_add_flag(s_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_pill, pill_click_cb, LV_EVENT_CLICKED, NULL);
    s_pill_label = lv_obj_get_child(s_pill, 0);

    /* 桃心 + 大号心率
     * 桃心用图片显示: 系统字体里没有 ♥(U+2665) 字形, 生成出来是空白,
     * 所以改成 tools/gen_heart_img.py 生成的 1bpp 位图, 显示时染成心率红 */
    lv_obj_t *heart = lv_img_create(root);
    lv_img_set_src(heart, &img_heart);
    lv_obj_set_pos(heart, ui_px(MARGIN + 2), ui_px(50));
    lv_img_set_zoom(heart, (uint16_t)(256.0f * ui_scale_factor()));
    lv_obj_set_style_img_recolor(heart, UI_COLOR_HR, 0);
    lv_obj_set_style_img_recolor_opa(heart, LV_OPA_COVER, 0);

    s_bpm = ui_label(root, "--", ui_font_digit(), UI_COLOR_HR);
    lv_obj_set_pos(s_bpm, ui_px(MARGIN - 4), ui_px(88));

    s_bpm_unit = ui_label(root, "bpm", ui_font_cn(), UI_COLOR_TEXT_DIM);

    s_hr_sub = ui_label(root, "静息 62 · 最高 128", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_set_pos(s_hr_sub, ui_px(MARGIN), ui_px(212));

    /* 右侧: 血氧卡片 */
    lv_obj_t *spo2_card = ui_card(root);
    lv_obj_set_size(spo2_card, ui_px(346), ui_px(150));
    lv_obj_set_pos(spo2_card, ui_px(430), ui_px(88));
    lv_obj_set_style_pad_all(spo2_card, ui_px(14), 0);

    lv_obj_t *spo2_title = ui_label(spo2_card, "血氧饱和度", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_align(spo2_title, LV_ALIGN_TOP_LEFT, 0, 0);

    s_spo2 = ui_label(spo2_card, "--", ui_font_num(40), UI_COLOR_CYAN);
    lv_obj_align(s_spo2, LV_ALIGN_LEFT_MID, 0, ui_px(-4));

    /* % 的位置在 update() 里跟着数字宽度重新对齐, 否则数字变宽后会压在 % 上 */
    s_spo2_unit = ui_label(spo2_card, "%", ui_font_cn(), UI_COLOR_CYAN);

    lv_obj_t *spo2_sub = ui_label(spo2_card, "SpO2 · 正常范围 95 - 100%", ui_font_cn(), UI_COLOR_TEXT_DIM);
    lv_obj_align(spo2_sub, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    /* 血氧小环形表 */
    s_spo2_ring = ui_ring(spo2_card, ui_px(86), UI_COLOR_CYAN);
    lv_obj_align(s_spo2_ring, LV_ALIGN_RIGHT_MID, 0, ui_px(-6));

    /* 底部: PPG 波形 */
    lv_obj_t *wave_card = ui_card(root);
    lv_obj_set_size(wave_card, ui_px(752), ui_px(170));
    lv_obj_set_pos(wave_card, ui_px(MARGIN), ui_px(258));
    lv_obj_set_style_pad_all(wave_card, ui_px(12), 0);
    lv_obj_set_flex_flow(wave_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(wave_card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    ui_label(wave_card, "PPG 原始波形 (RED / IR)", ui_font_cn(), UI_COLOR_TEXT_DIM);

    s_wave = lv_line_create(wave_card);
    lv_obj_set_size(s_wave, LV_PCT(100), ui_px(84));
    lv_obj_set_style_line_color(s_wave, UI_COLOR_SPORT, 0);
    lv_obj_set_style_line_width(s_wave, 2, 0);
    lv_obj_set_style_line_rounded(s_wave, true, 0);

    s_quality = ui_label(wave_card, "", ui_font_cn(), UI_COLOR_TEXT_DIM);

    return root;
}

/**
 * @brief   刷新心率血氧页面
 */
static void hr_update(lv_obj_t *root, const app_data_t *d)
{
    LV_UNUSED(root);

    /* 大号心率数字 */
    if (s_bpm != NULL)
    {
        if (d->hr_state == APP_HR_STATE_OK)
        {
            lv_label_set_text_fmt(s_bpm, "%u", (unsigned)d->hr_bpm);
        }
        else
        {
            lv_label_set_text(s_bpm, "--");
        }

        /* 单位跟着数字走, 数字宽度会变 */
        lv_obj_align_to(s_bpm_unit, s_bpm, LV_ALIGN_OUT_RIGHT_BOTTOM, ui_px(10), -ui_px(34));
    }

    if (s_hr_sub != NULL)
    {
        if (d->hr_state == APP_HR_STATE_MEASURING)
        {
            lv_label_set_text(s_hr_sub, "测量中, 请保持静止");
        }
        else if (d->hr_state == APP_HR_STATE_FAIL)
        {
            lv_label_set_text(s_hr_sub, "信号弱, 请戴紧后重测");
        }
        else
        {
            lv_label_set_text(s_hr_sub, "静息 62 · 最高 128");
        }
    }

    /* 右上胶囊: 测量中显示倒计时 */
    if (s_pill_label != NULL)
    {
        if (d->hr_state == APP_HR_STATE_MEASURING)
        {
            uint16_t left = app_data_hr_measure_left();
            lv_label_set_text_fmt(s_pill_label, "测量中 00:%02u", (unsigned)left);
        }
        else
        {
            lv_label_set_text(s_pill_label, "立即测量");
        }
    }

    /* 血氧 + 小环 */
    if (s_spo2 != NULL)
    {
        if (d->hr_state == APP_HR_STATE_OK)
        {
            lv_label_set_text_fmt(s_spo2, "%u", (unsigned)d->spo2);
        }
        else
        {
            lv_label_set_text(s_spo2, "--");
        }

        /* 数字宽度会变("--" -> "97"), 每次刷新都重新对齐百分号 */
        if (s_spo2_unit != NULL)
        {
            lv_obj_align_to(s_spo2_unit, s_spo2, LV_ALIGN_OUT_RIGHT_BOTTOM, ui_px(4), -ui_px(6));
        }
    }

    ui_ring_set(s_spo2_ring, (d->hr_state == APP_HR_STATE_OK) ? d->spo2 : 0, 100);

    /* 信号质量说明 */
    if (s_quality != NULL)
    {
        const char *q = "信号质量 弱";

        if (d->hr_quality >= 80)      q = "信号质量 良好 · 灌注指数 1.8%";
        else if (d->hr_quality >= 50) q = "信号质量 一般 · 请保持静止";

        lv_label_set_text(s_quality, q);
    }

    /* PPG 波形: 测试数据用正弦波模拟, 接 MAX30102 后换成真实采样点 */
    if (s_wave != NULL)
    {
        lv_coord_t w = lv_obj_get_width(s_wave);
        lv_coord_t h = lv_obj_get_height(s_wave);

        if (w > 0 && h > 0)
        {
            lv_coord_t mid = h / 2;
            lv_coord_t amp = h / 3;
            float step_x = (float)w / (float)(HR_WAVE_POINTS - 1);

            s_phase += 0.35f;
            if (s_phase > 6.2832f) s_phase -= 6.2832f;

            for (int i = 0; i < HR_WAVE_POINTS; i++)
            {
                float t = (float)i / (float)HR_WAVE_POINTS * 6.2832f * 3.0f + s_phase;
                float v = sinf(t) * 0.7f + sinf(t * 2.0f) * 0.3f;

                s_points[i].x = (lv_coord_t)(step_x * i);
                s_points[i].y = (lv_coord_t)(mid - amp * v);
            }

            lv_line_set_points(s_wave, s_points, HR_WAVE_POINTS);
        }
    }
}

/* 页面注册 */
const ui_page_t ui_page_hr =
{
    .name     = "心率血氧",
    .create   = hr_create,
    .update   = hr_update,
    .on_enter = NULL,
    .on_leave = NULL,
};
