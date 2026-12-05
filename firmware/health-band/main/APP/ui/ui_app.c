/**
 ****************************************************************************************************
 * @file        ui_app.c
 * @brief       界面框架: 页面容器 + 六页面 + 右上角电量 + 底部页点 + 切页手势
 ****************************************************************************************************
 * @attention
 *
 *  按设计稿(图 16/17/18)的框架实现:
 *      - 没有顶部标题栏: 页面标题由各页面自己画在左上角;
 *      - 右上角固定显示"100% + 电池图标"(整机 USB 供电, 电量固定 100%);
 *      - 底部只有 6 个页点, 不显示左右箭头(设计稿用左右滑动切页);
 *      - 页点在原设计里只做指示, 这里额外做成可点击, 方便没有触摸手势时也能切页。
 *
 *  切页: 左右滑动(手势) 或 点底部页点。
 *  刷新: 1 s 推进测试数据, 200 ms 刷新当前页面。
 *
 ****************************************************************************************************
 */

#include "ui_app.h"

#include "esp_log.h"

#include "app_data.h"
#include "ui_page.h"
#include "ui_popup.h"

#define TAG     "health_band"

/* 切页动画时长(ms); 全屏刷新时动画比较费, 觉得卡就改成 0 */
#define UI_PAGE_ANIM_MS     150

/* 底部页点区高度 / 页点大小 */
#define UI_DOTS_BAR_H       34
#define UI_DOT_SIZE         8
#define UI_DOT_HIT          26

/*==============================================================================
 *  内部变量
 *============================================================================*/
static lv_obj_t *s_scr = NULL;
static lv_obj_t *s_page_area = NULL;
static lv_obj_t *s_dots[UI_PAGE_COUNT] = {0};
static lv_obj_t *s_roots[UI_PAGE_COUNT] = {0};
static lv_obj_t *s_battery_txt = NULL;
static int       s_cur = UI_PAGE_WATCHFACE;
static lv_obj_t *s_anim_old = NULL;
static bool      s_anim_busy = false;

/*==============================================================================
 *  内部函数
 *============================================================================*/

/**
 * @brief   按索引取页面描述
 * @param   id : 页面索引
 * @retval  页面描述, 越界返回 NULL
 */
const ui_page_t *ui_page_get(ui_page_id_t id)
{
    static const ui_page_t *const pages[UI_PAGE_COUNT] =
    {
        &ui_page_watchface,
        &ui_page_sport,
        &ui_page_hr,
        &ui_page_temp,
        &ui_page_sedentary,
        &ui_page_settings,
    };

    if ((int)id < 0 || (int)id >= UI_PAGE_COUNT)
    {
        return NULL;
    }

    return pages[id];
}

/**
 * @brief   刷新底部页点: 当前页青绿, 其余暗色
 * @param   无
 * @retval  无
 */
static void dots_update(void)
{
    for (int i = 0; i < UI_PAGE_COUNT; i++)
    {
        if (s_dots[i] == NULL) continue;

        lv_obj_t *dot = lv_obj_get_child(s_dots[i], 0);

        if (dot != NULL)
        {
            lv_obj_set_style_bg_color(dot, (i == s_cur) ? UI_COLOR_SPORT : UI_COLOR_BORDER, 0);
        }
    }
}

/**
 * @brief   切页动画: 修改 x 坐标
 */
static void slide_anim_cb(void *var, int32_t v)
{
    lv_obj_set_x((lv_obj_t *)var, (lv_coord_t)v);
}

/**
 * @brief   切页动画结束: 隐藏旧页并复位
 */
static void slide_ready_cb(lv_anim_t *a)
{
    LV_UNUSED(a);

    if (s_anim_old != NULL)
    {
        lv_obj_add_flag(s_anim_old, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_x(s_anim_old, 0);
        s_anim_old = NULL;
    }

    s_anim_busy = false;
}

/**
 * @brief   显示指定页面
 * @param   id   : 目标页
 * @param   dir  : +1 从右滑入, -1 从左滑入
 * @param   anim : 是否使用动画
 */
static void page_show(int id, int dir, bool anim)
{
    lv_obj_t *old_root = s_roots[s_cur];
    lv_obj_t *new_root = s_roots[id];

    s_cur = id;

    lv_obj_clear_flag(new_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(new_root);

    if (!anim || (UI_PAGE_ANIM_MS <= 0))
    {
        if (old_root != NULL && old_root != new_root)
        {
            lv_obj_add_flag(old_root, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_x(old_root, 0);
        }
        lv_obj_set_x(new_root, 0);
        dots_update();
        return;
    }

    lv_coord_t w = ui_screen_w();
    lv_coord_t from = (dir > 0) ? w : -w;

    lv_obj_set_x(new_root, from);
    s_anim_old = old_root;
    s_anim_busy = true;

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, new_root);
    lv_anim_set_exec_cb(&a, slide_anim_cb);
    lv_anim_set_values(&a, from, 0);
    lv_anim_set_time(&a, UI_PAGE_ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_ready_cb(&a, slide_ready_cb);
    lv_anim_start(&a);

    dots_update();
}

/**
 * @brief   执行切页: 生命周期回调 + 显示切换
 */
static void goto_page(int id, int dir, bool anim)
{
    const ui_page_t *old_p = ui_page_get((ui_page_id_t)s_cur);
    const ui_page_t *new_p = ui_page_get((ui_page_id_t)id);

    if (old_p != NULL && old_p->on_leave != NULL) old_p->on_leave(s_roots[s_cur]);
    if (new_p != NULL && new_p->on_enter != NULL) new_p->on_enter(s_roots[id]);

    page_show(id, dir, anim);
}

/**
 * @brief   切到指定页面
 */
void ui_app_goto(ui_page_id_t id, bool anim)
{
    if ((int)id < 0 || (int)id >= UI_PAGE_COUNT) return;
    if (id == (ui_page_id_t)s_cur) return;
    if (s_anim_busy || ui_popup_is_open()) return;

    goto_page((int)id, (id > (ui_page_id_t)s_cur) ? 1 : -1, anim);
}

/**
 * @brief   下一页(环形)
 */
void ui_app_next(void)
{
    if (s_anim_busy || ui_popup_is_open()) return;

    goto_page((s_cur + 1) % UI_PAGE_COUNT, 1, true);
}

/**
 * @brief   上一页(环形)
 */
void ui_app_prev(void)
{
    if (s_anim_busy || ui_popup_is_open()) return;

    goto_page((s_cur == 0) ? (UI_PAGE_COUNT - 1) : (s_cur - 1), -1, true);
}

int ui_app_current(void)
{
    return s_cur;
}

/*==============================================================================
 *  事件回调
 *============================================================================*/

/**
 * @brief   页面区手势: 左右滑动切页
 */
static void page_gesture_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    lv_indev_t *indev = lv_indev_get_act();

    if (indev == NULL || ui_popup_is_open()) return;

    lv_dir_t dir = lv_indev_get_gesture_dir(indev);

    if (dir == LV_DIR_LEFT)
    {
        ui_app_next();
        lv_indev_wait_release(indev);
    }
    else if (dir == LV_DIR_RIGHT)
    {
        ui_app_prev();
        lv_indev_wait_release(indev);
    }
}

/**
 * @brief   点页点跳到对应页面(设计稿里页点只指示, 这里做成可点击的便捷操作)
 */
static void dot_click_cb(lv_event_t *e)
{
    uintptr_t idx = (uintptr_t)lv_event_get_user_data(e);

    ui_app_goto((ui_page_id_t)idx, true);
}

/**
 * @brief   1 s 定时器: 推进测试数据
 */
static void clock_timer_cb(lv_timer_t *t)
{
    LV_UNUSED(t);

    app_data_demo_tick();
}

/**
 * @brief   200 ms 定时器: 刷新电量与当前页面, 检查久坐提醒
 */
static void refresh_timer_cb(lv_timer_t *t)
{
    LV_UNUSED(t);

    app_data_t d;
    app_data_snapshot(&d);

    if (s_battery_txt != NULL)
    {
        lv_label_set_text_fmt(s_battery_txt, "%u%%", (unsigned)d.battery);
    }

    const ui_page_t *p = ui_page_get((ui_page_id_t)s_cur);

    if (p != NULL && p->update != NULL && s_roots[s_cur] != NULL)
    {
        p->update(s_roots[s_cur], &d);
    }

    if (!ui_popup_is_open() && app_data_sit_alert_pending())
    {
        ui_popup_sedentary(d.sit_minutes, d.sit_threshold);
    }
}

/*==============================================================================
 *  界面搭建
 *============================================================================*/

/**
 * @brief   右上角电量: "100%" + 电池图标(外壳 + 绿色电量条 + 正极头)
 * @note    电池固定 100%, 课程不接 ADC, 不做充电管理
 */
static void create_battery(void)
{
    lv_obj_t *box = lv_obj_create(s_scr);

    lv_obj_set_size(box, LV_SIZE_CONTENT, ui_px(18));
    lv_obj_align(box, LV_ALIGN_TOP_RIGHT, -ui_px(24), ui_px(22));
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(box, ui_px(6), 0);

    s_battery_txt = ui_label(box, "100%", ui_font_num(16), UI_COLOR_TEXT_DIM);

    /* 电池外壳 */
    lv_obj_t *shell = lv_obj_create(box);
    lv_obj_set_size(shell, ui_px(28), ui_px(14));
    lv_obj_set_style_bg_opa(shell, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(shell, 1, 0);
    lv_obj_set_style_border_color(shell, UI_COLOR_TEXT_DIM, 0);
    lv_obj_set_style_radius(shell, ui_px(3), 0);
    lv_obj_set_style_pad_all(shell, 0, 0);
    lv_obj_clear_flag(shell, LV_OBJ_FLAG_SCROLLABLE);

    /* 内部电量条(满格) */
    lv_obj_t *fill = lv_obj_create(shell);
    lv_obj_set_size(fill, ui_px(22), ui_px(8));
    lv_obj_align(fill, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(fill, UI_COLOR_GREEN, 0);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(fill, 0, 0);
    lv_obj_set_style_radius(fill, ui_px(2), 0);
    lv_obj_set_style_pad_all(fill, 0, 0);
    lv_obj_clear_flag(fill, LV_OBJ_FLAG_SCROLLABLE);

    /* 正极头 */
    lv_obj_t *tip = lv_obj_create(box);
    lv_obj_set_size(tip, ui_px(3), ui_px(6));
    lv_obj_set_style_bg_color(tip, UI_COLOR_TEXT_DIM, 0);
    lv_obj_set_style_bg_opa(tip, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tip, 0, 0);
    lv_obj_set_style_radius(tip, ui_px(1), 0);
    lv_obj_set_style_pad_all(tip, 0, 0);
    lv_obj_clear_flag(tip, LV_OBJ_FLAG_SCROLLABLE);
}

/**
 * @brief   底部页点(L0): 6 个点, 当前页青绿; 每个点带一个透明的大点击区
 */
static void create_dots(void)
{
    lv_obj_t *bar = lv_obj_create(s_scr);

    lv_obj_set_size(bar, LV_SIZE_CONTENT, ui_px(UI_DOTS_BAR_H));
    lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    for (int i = 0; i < UI_PAGE_COUNT; i++)
    {
        /* 透明点击区, 保证点得到 */
        lv_obj_t *hit = lv_obj_create(bar);
        lv_obj_set_size(hit, ui_px(UI_DOT_HIT), ui_px(UI_DOTS_BAR_H));
        lv_obj_set_style_bg_opa(hit, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(hit, 0, 0);
        lv_obj_set_style_pad_all(hit, 0, 0);
        lv_obj_clear_flag(hit, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(hit, dot_click_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);

        lv_obj_t *dot = lv_obj_create(hit);
        lv_obj_set_size(dot, ui_px(UI_DOT_SIZE), ui_px(UI_DOT_SIZE));
        lv_obj_center(dot);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(dot, 0, 0);
        lv_obj_set_style_bg_color(dot, UI_COLOR_BORDER, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);

        s_dots[i] = hit;
    }
}

/**
 * @brief   创建六个页面
 * @note    尺寸必须用 LV_PCT, 不能用 lv_obj_get_height() 量 —— 那时布局还没执行, 量到是 0
 */
static void create_pages(void)
{
    for (int i = 0; i < UI_PAGE_COUNT; i++)
    {
        const ui_page_t *p = ui_page_get((ui_page_id_t)i);

        if (p == NULL || p->create == NULL) continue;

        s_roots[i] = p->create(s_page_area);

        if (s_roots[i] != NULL)
        {
            lv_obj_set_size(s_roots[i], LV_PCT(100), LV_PCT(100));
            lv_obj_set_pos(s_roots[i], 0, 0);
            lv_obj_set_style_bg_opa(s_roots[i], LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(s_roots[i], 0, 0);
            lv_obj_set_style_pad_all(s_roots[i], 0, 0);

            if (i != 0) lv_obj_add_flag(s_roots[i], LV_OBJ_FLAG_HIDDEN);
        }
        else
        {
            ESP_LOGE(TAG, "page %d create failed (LVGL 内存不足?)", i);
        }
    }
}

/**
 * @brief   创建整个界面
 * @note    调用前必须完成 lv_init / 显示 / 触摸初始化
 * @param   无
 * @retval  无
 */
void ui_app_start(void)
{
    /* 1. 主题 */
    lv_coord_t hor = lv_disp_get_hor_res(NULL);
    lv_coord_t ver = lv_disp_get_ver_res(NULL);

    ui_theme_init(hor, ver);
    ESP_LOGI(TAG, "screen %dx%d, scale %.2f", (int)hor, (int)ver, ui_scale_factor());

    /* 2. 数据层 */
    app_data_init();

    /* 3. 根屏幕 */
    s_scr = lv_scr_act();
    ui_style_screen(s_scr);

    /* 4. 页面容器: 顶部不留状态栏, 底部留出页点 */
    s_page_area = lv_obj_create(s_scr);
    lv_obj_set_size(s_page_area, LV_PCT(100), ver - ui_px(UI_DOTS_BAR_H));
    lv_obj_align(s_page_area, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_opa(s_page_area, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_page_area, 0, 0);
    lv_obj_set_style_pad_all(s_page_area, 0, 0);
    lv_obj_clear_flag(s_page_area, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_page_area, page_gesture_cb, LV_EVENT_GESTURE, NULL);

    /* 5. 六个页面 */
    create_pages();

    /* 6. 右上角电量 + 底部页点(在页面之上) */
    create_battery();
    create_dots();
    dots_update();

    /* 7. 立即布局一次, 后面取宽高/做动画才有真实尺寸 */
    lv_obj_update_layout(s_scr);

    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    ESP_LOGI(TAG, "LVGL heap: %u%% used, free %u B, biggest %u B",
             (unsigned)mon.used_pct, (unsigned)mon.free_size, (unsigned)mon.free_biggest_size);

    /* 8. 定时器 */
    lv_timer_create(clock_timer_cb, 1000, NULL);
    lv_timer_create(refresh_timer_cb, 200, NULL);
}
