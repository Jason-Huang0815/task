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
 *  刷新: 200 ms 刷新一次当前页面(刷新节流, 避免数据事件把 CPU 全吃掉);
 *        久坐提醒由核 1 通过事件组主动通知, 走 ui_app_on_sit_alert() 立即弹窗。
 *
 *  滑动手势为什么要"冒泡":
 *      LVGL 的 LV_EVENT_GESTURE 只发给"手指按下去时命中的那个对象"(act_obj),
 *      默认不往上传递。页面根节点铺满整个页面区, 卡片/文字/按钮又铺满页面,
 *      所以手势永远停在最里层, 挂在页面容器上的回调根本收不到 —— 这就是"滑不动"的原因。
 *      解法是给页面树里每个对象都打上 LV_OBJ_FLAG_GESTURE_BUBBLE, LVGL 就会沿着父链
 *      一路往上找, 直到遇到没有该标志的对象为止(lv_indev.c 的 indev_gesture())。
 *      于是把回调挂在 s_scr 上, 而 s_scr 自己不带这个标志 —— 手势最终一定落到 s_scr。
 *
 *  @note  本文件的全部函数只在核 0 的 ui 任务里被调用(LVGL 非线程安全)。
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
static lv_obj_t *s_anim_new = NULL;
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

    s_anim_new  = NULL;
    s_anim_busy = false;
}

/**
 * @brief   立刻结束正在播放的切页动画, 把画面收敛到"当前页完全显示"
 * @note    手指连续快划时, 上一段 150 ms 的动画还没播完就又来了下一次滑动。
 *          若直接开新动画, 两段动画会同时改两个对象的 x, 旧页还会被上一次的 ready_cb
 *          盖回来, 画面就乱了。所以先把上一段收尾, 再决定下一步。
 */
static void page_anim_stop(void)
{
    if (!s_anim_busy)
    {
        return;
    }

    if (s_anim_new != NULL)
    {
        lv_anim_del(s_anim_new, slide_anim_cb);     /* 停掉动画, 但对象留着 */
        lv_obj_set_x(s_anim_new, 0);
        s_anim_new = NULL;
    }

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
    /* 上一次切页还没播完: 先收尾, 并且这一次直接硬切, 不再叠动画
       (叠加的话新页会从屏幕外重新滑一遍, 视觉上是"闪一下又重来") */
    if (s_anim_busy)
    {
        page_anim_stop();
        anim = false;
    }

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
    s_anim_old  = old_root;
    s_anim_new  = new_root;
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
 * @note    不再因为"动画还在播"而丢弃请求: 连划/连点时会打断上一段动画直接切过去,
 *          否则用户手快一点就有几次操作被静默吃掉, 手感很"木"。
 */
void ui_app_goto(ui_page_id_t id, bool anim)
{
    if ((int)id < 0 || (int)id >= UI_PAGE_COUNT) return;
    if (id == (ui_page_id_t)s_cur) return;
    if (ui_popup_is_open()) return;

    goto_page((int)id, (id > (ui_page_id_t)s_cur) ? 1 : -1, anim);
}

/**
 * @brief   下一页(环形)
 */
void ui_app_next(void)
{
    if (ui_popup_is_open()) return;

    goto_page((s_cur + 1) % UI_PAGE_COUNT, 1, true);
}

/**
 * @brief   上一页(环形)
 */
void ui_app_prev(void)
{
    if (ui_popup_is_open()) return;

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
 * @note    回调挂在 s_scr 上。LVGL 只会把 LV_EVENT_GESTURE 发给"按下时命中的对象",
 *          所以下面用 gesture_bubble_recursive() 给页面树里每个对象都打上
 *          LV_OBJ_FLAG_GESTURE_BUBBLE, 让手势沿着父链一路冒泡到这里。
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
        lv_indev_wait_release(indev);       /* 一次滑动只切一页, 松手前不再触发 */
    }
    else if (dir == LV_DIR_RIGHT)
    {
        ui_app_prev();
        lv_indev_wait_release(indev);
    }
}

/**
 * @brief   判断对象是否是"靠拖动调值"的控件
 * @note    滑块/开关/圆弧本身就是让手指横着拖的, 如果它们也把手势冒泡上去,
 *          调一次亮度就会顺手翻一页。
 *
 *          **必须再加一条 CLICKABLE 判断**: 本工程的进度圆环 `ui_ring()` 也是 lv_arc,
 *          但它是纯装饰(旋钮层被删掉、CLICKABLE 被清掉), 根本不可能成为 act_obj。
 *          如果把它也当成拖动控件, 就会白白把它所在的卡片和页面根一起摘出冒泡链,
 *          结果那一整页都滑不动了。
 */
static bool is_drag_widget(lv_obj_t *obj)
{
    if (!lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE)) return false;

    return lv_obj_check_type(obj, &lv_slider_class)
        || lv_obj_check_type(obj, &lv_switch_class)
        || lv_obj_check_type(obj, &lv_arc_class);
}

/**
 * @brief   把某个对象及其外面一层父容器一起摘出"手势冒泡链"
 * @param   obj : 直接承载拖动控件的容器
 * @note    为什么要往上清**两层**而不是一层:
 *
 *          设置页的结构是  行(48 px) → 右侧控件容器(高度随内容, 约 28 px) → 滑块(6 px)。
 *          手指落在"行里、控件容器外"那圈空白上时, 命中测试得到的是**行**,
 *          不是控件容器 —— 只清一层的话, 这种"差几像素"的按压仍然会从行冒到页面根,
 *          于是又变成翻页。清到两层, 整行都是切页手势的死区, 手感才真正稳。
 *
 *          循环用 i < 2 限住, 不要无脑往上清: 再往上就是页面根/屏幕,
 *          清了会让整页都滑不动。下面还额外挡了一道 —— 页面根节点本身永不摘除。
 */
static void gesture_bubble_cut(lv_obj_t *obj)
{
    for (int i = 0; i < 2 && obj != NULL && obj != s_scr; i++)
    {
        /* 页面根节点铺满整个页面区, 一旦摘掉, 这一页就再也滑不动了 */
        if (lv_obj_get_parent(obj) == s_page_area) break;

        lv_obj_clear_flag(obj, LV_OBJ_FLAG_GESTURE_BUBBLE);
        obj = lv_obj_get_parent(obj);
    }
}

/**
 * @brief   给界面树打上"手势向上冒泡"标志
 * @param   obj : 从这个对象的子对象开始处理(自己不加)
 * @note    两条规则缺一不可:
 *
 *          ① **拖动控件本身不加** —— 滑块/开关/圆弧自己处理横向拖动, 不能让它变成切页;
 *          ② **承载它的容器(连同外面那层行)也不加** —— 这一条是后来补的, 原因是:
 *             滑块只有 6 px 高, 手指按下去多半落在它所在的那一行(48 px 高)上。
 *             如果那一行还带着冒泡标志, 用户"想拖滑块"就会变成"翻了一页"。
 *             把这一行从冒泡链上摘掉之后, 差几像素没按到滑块的结果是**什么都不发生**,
 *             而不是突然跳页 —— 这层容器就成了切页手势的死区, 手感稳得多。
 *
 *          s_scr 自己不能加: LVGL 的 indev_gesture() 是"只要当前对象带这个标志就往父节点走",
 *          一旦 s_scr 也带上, 手势会被送到屏幕之上, 回调就收不到了。
 */
static void gesture_bubble_apply(lv_obj_t *obj)
{
    uint32_t cnt = lv_obj_get_child_cnt(obj);

    for (uint32_t i = 0; i < cnt; i++)
    {
        lv_obj_t *child = lv_obj_get_child(obj, i);

        if (is_drag_widget(child))
        {
            gesture_bubble_cut(obj);        /* 规则 ②: 容器 + 外面那层行 */
            continue;                       /* 规则 ①: 拖动控件自己也不往下走 */
        }

        lv_obj_add_flag(child, LV_OBJ_FLAG_GESTURE_BUBBLE);
        gesture_bubble_apply(child);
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
 * @brief   200 ms 定时器: 刷新电量与当前页面, 检查久坐提醒
 * @note    这里是"刷新节流"的地方: 核 1 每秒会写很多次数据(步数/心率/体温),
 *          如果每次写都重画 800×480, CPU 会被刷屏拖死。统一按 5 Hz 刷新即可。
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

    ui_app_on_sit_alert();
}

/**
 * @brief   检查并弹出久坐提醒
 * @note    两个触发点:
 *            1. 核 1 置位 APP_EVT_SIT_ALERT 时, ui 任务立刻调用(毫秒级响应);
 *            2. 200 ms 刷新定时器兜底(事件丢失也不会漏掉提醒)。
 *          app_data_sit_alert_pending() 取过一次就清零, 所以不会重复弹窗。
 */
void ui_app_on_sit_alert(void)
{
    if (ui_popup_is_open())
    {
        return;
    }

    if (app_data_sit_alert_pending())
    {
        app_data_t d;

        app_data_snapshot(&d);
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

    /* 2. 根屏幕 */
    s_scr = lv_scr_act();
    ui_style_screen(s_scr);

    /* 3. 页面容器: 顶部不留状态栏, 底部留出页点 */
    s_page_area = lv_obj_create(s_scr);
    lv_obj_set_size(s_page_area, LV_PCT(100), ver - ui_px(UI_DOTS_BAR_H));
    lv_obj_align(s_page_area, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_opa(s_page_area, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_page_area, 0, 0);
    lv_obj_set_style_pad_all(s_page_area, 0, 0);
    lv_obj_clear_flag(s_page_area, LV_OBJ_FLAG_SCROLLABLE);

    /* 4. 六个页面 */
    create_pages();

    /* 5. 右上角电量 + 底部页点(在页面之上) */
    create_battery();
    create_dots();
    dots_update();

    /* 6. 手势: 回调挂根屏幕, 并让整棵界面树的手势都能冒泡上来
          —— 这样手指落在卡片、文字、按钮上滑, 也照样能切页, 不必去戳空白处。
          滑块/开关所在的整行会被自动摘出冒泡链(见 gesture_bubble_apply), 避免"拖滑块变翻页" */
    gesture_bubble_apply(s_scr);
    lv_obj_add_event_cb(s_scr, page_gesture_cb, LV_EVENT_GESTURE, NULL);

    /* 7. 立即布局一次, 后面取宽高/做动画才有真实尺寸 */
    lv_obj_update_layout(s_scr);

    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    ESP_LOGI(TAG, "LVGL heap: %u%% used, free %u B, biggest %u B",
             (unsigned)mon.used_pct, (unsigned)mon.free_size, (unsigned)mon.free_biggest_size);

    /* 8. 定时器: 只保留 200 ms 刷新(数据由核 1 的算法任务写入) */
    lv_timer_create(refresh_timer_cb, 200, NULL);
}
