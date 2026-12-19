/**
 ****************************************************************************************************
 * @file        ui_theme.c
 * @brief       手环界面主题实现: 缩放、字体、卡片/按钮/胶囊/环形进度
 ****************************************************************************************************
 */

#include "ui_theme.h"

/* 中文字库: tools/gen_font.py 生成(4bpp), 大屏 20 px / 小屏 16 px */
LV_FONT_DECLARE(lv_font_cn_20)
LV_FONT_DECLARE(lv_font_cn_16)

/* 大号数字字库: 表盘时间、体温、心率等(设计稿要求 112 px) */
LV_FONT_DECLARE(lv_font_digit_112)
LV_FONT_DECLARE(lv_font_digit_64)

static float s_scale = 1.0f;
static lv_coord_t s_hor = UI_DESIGN_W;
static lv_coord_t s_ver = UI_DESIGN_H;

/**
 * @brief   根据实际屏幕分辨率计算缩放比
 * @note    工程支持 480×272 与 800×480 两种 4.3 寸 RGB 屏, 统一按 800×480 设计后等比缩放
 * @param   hor_res : 水平分辨率
 * @param   ver_res : 垂直分辨率
 * @retval  无
 */
void ui_theme_init(lv_coord_t hor_res, lv_coord_t ver_res)
{
    s_hor = hor_res;
    s_ver = ver_res;

    float sx = (float)hor_res / (float)UI_DESIGN_W;
    float sy = (float)ver_res / (float)UI_DESIGN_H;

    s_scale = (sx < sy) ? sx : sy;

    if (s_scale < 0.5f) s_scale = 0.5f;
    if (s_scale > 1.5f) s_scale = 1.5f;
}

/**
 * @brief   设计尺寸(按 800×480)换算成实际像素
 * @param   design_px : 设计稿像素
 * @retval  实际像素, 最小 1
 */
lv_coord_t ui_px(int design_px)
{
    lv_coord_t v = (lv_coord_t)((float)design_px * s_scale + 0.5f);

    return (v < 1) ? 1 : v;
}

lv_coord_t ui_screen_w(void)
{
    return s_hor;
}

lv_coord_t ui_screen_h(void)
{
    return s_ver;
}

float ui_scale_factor(void)
{
    return s_scale;
}

/**
 * @brief   中文字体
 * @note    800×480 用 20 px, 480×272 用 16 px, 保证字与控件比例协调
 * @param   无
 * @retval  字体指针
 */
const lv_font_t *ui_font_cn(void)
{
    return (s_scale >= 0.85f) ? &lv_font_cn_20 : &lv_font_cn_16;
}

/**
 * @brief   数字字体: 按设计字号挑最接近的内置 Montserrat 字号
 * @note    先按缩放比换算实际像素再挑字号, 避免小屏上字比卡片大海被裁掉
 * @param   design_px : 设计稿字号
 * @retval  字体指针
 */
const lv_font_t *ui_font_num(int design_px)
{
    int px = (int)((float)design_px * s_scale + 0.5f);

    if (px >= 40) return &lv_font_montserrat_48;
    if (px >= 28) return &lv_font_montserrat_32;
    if (px >= 22) return &lv_font_montserrat_24;
    if (px >= 18) return &lv_font_montserrat_20;
    if (px >= 15) return &lv_font_montserrat_16;

    return &lv_font_montserrat_14;
}

/**
 * @brief   大号数字字体(设计稿的时间/体温/心率那种 112 px 数字)
 * @param   无
 * @retval  字体指针
 */
const lv_font_t *ui_font_digit(void)
{
    return (s_scale >= 0.85f) ? &lv_font_digit_112 : &lv_font_digit_64;
}

/**
 * @brief   页面背景样式
 * @param   scr : 屏幕或容器
 * @retval  无
 */
void ui_style_screen(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_set_style_text_color(scr, UI_COLOR_TEXT, 0);
    lv_obj_set_style_text_font(scr, ui_font_cn(), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
}

/**
 * @brief   创建卡片
 * @note    圆角 16 px、1 px 描边、内边距 14 px, 不用阴影(嵌入式太贵)
 * @param   parent : 父对象
 * @retval  卡片对象
 */
lv_obj_t *ui_card(lv_obj_t *parent)
{
    lv_obj_t *card = lv_obj_create(parent);

    lv_obj_set_style_bg_color(card, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, ui_px(16), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, UI_COLOR_BORDER, 0);
    lv_obj_set_style_pad_all(card, ui_px(14), 0);
    lv_obj_set_style_shadow_width(card, 0, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    return card;
}

/**
 * @brief   创建文本
 * @param   parent : 父对象
 * @param   txt    : 内容(UTF-8)
 * @param   font   : 字体, NULL 表示中文字体
 * @param   color  : 颜色
 * @retval  文本对象
 */
lv_obj_t *ui_label(lv_obj_t *parent, const char *txt, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *label = lv_label_create(parent);

    lv_label_set_text(label, txt);
    lv_obj_set_style_text_font(label, (font != NULL) ? font : ui_font_cn(), 0);
    lv_obj_set_style_text_color(label, color, 0);

    return label;
}

/**
 * @brief   创建按钮
 * @param   parent : 父对象
 * @param   txt    : 文字
 * @param   w/h    : 尺寸(实际像素)
 * @param   bg     : 底色
 * @param   cb     : 点击回调
 * @param   user   : 回调用户数据
 * @retval  按钮对象
 * @note    加了 LV_STATE_PRESSED 的高亮底色: 手指一按下(不是松手)就立刻变亮,
 *          这是"跟手"感的关键 —— 用户判断有没有响应, 看的是按下瞬间的画面变化。
 */
lv_obj_t *ui_button(lv_obj_t *parent, const char *txt, lv_coord_t w, lv_coord_t h,
                    lv_color_t bg, lv_event_cb_t cb, void *user)
{
    lv_obj_t *btn = lv_btn_create(parent);

    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_bg_color(btn, bg, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn, h / 2, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);

    /* 按下态: 同色系提亮, 不用过渡动画(全屏重绘下过渡反而更费) */
    lv_obj_set_style_bg_color(btn, lv_color_lighten(bg, 50), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_STATE_PRESSED);

    if (cb != NULL)
    {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user);
    }

    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, txt);
    lv_obj_set_style_text_font(label, ui_font_cn(), 0);
    lv_obj_set_style_text_color(label, UI_COLOR_TEXT, 0);
    lv_obj_center(label);

    return btn;
}

/**
 * @brief   创建胶囊标签(设计稿里"目标 10,000""测量中 00:06""正常"那种)
 * @param   parent : 父对象
 * @param   txt    : 文字
 * @param   fg     : 文字颜色
 * @param   bg     : 底色
 * @param   w/h    : 尺寸
 * @retval  胶囊对象
 */
lv_obj_t *ui_pill(lv_obj_t *parent, const char *txt, lv_color_t fg, lv_color_t bg,
                  lv_coord_t w, lv_coord_t h)
{
    lv_obj_t *pill = lv_obj_create(parent);

    lv_obj_set_size(pill, w, h);
    lv_obj_set_style_bg_color(pill, bg, 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(pill, h / 2, 0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_border_color(pill, fg, 0);
    lv_obj_set_style_border_opa(pill, LV_OPA_30, 0);
    lv_obj_set_style_pad_all(pill, 0, 0);
    lv_obj_clear_flag(pill, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *label = lv_label_create(pill);
    lv_label_set_text(label, txt);
    lv_obj_set_style_text_font(label, ui_font_cn(), 0);
    lv_obj_set_style_text_color(label, fg, 0);
    lv_obj_center(label);

    return pill;
}

/**
 * @brief   创建环形进度(270° 圆弧, 从 135° 到 405°)
 * @note    去掉旋钮层, 只当进度圈用; 底圈用暗色, 指示层用指定颜色
 * @param   parent : 父对象
 * @param   size   : 直径(实际像素)
 * @param   color  : 进度颜色
 * @retval  环形对象
 */
lv_obj_t *ui_ring(lv_obj_t *parent, lv_coord_t size, lv_color_t color)
{
    lv_obj_t *ring = lv_arc_create(parent);

    lv_obj_set_size(ring, size, size);
    lv_arc_set_bg_angles(ring, 135, 405);
    lv_arc_set_range(ring, 0, 100);
    lv_arc_set_value(ring, 0);
    lv_obj_remove_style(ring, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(ring, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_set_style_arc_color(ring, UI_COLOR_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ring, ui_px(14), LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(ring, true, LV_PART_MAIN);
    lv_obj_set_style_arc_color(ring, color, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(ring, ui_px(14), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(ring, true, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, LV_PART_MAIN);

    return ring;
}

/**
 * @brief   千分位格式化(设计稿里步数写成 "6,842")
 * @param   v        : 数值
 * @param   buf      : 输出缓冲区
 * @param   buf_size : 缓冲区大小
 * @retval  缓冲区指针
 */
const char *ui_fmt_thousand(uint32_t v, char *buf, size_t buf_size)
{
    char tmp[16];
    int n = 0;
    int i = 0;

    /* 先倒着把数字拆出来 */
    do
    {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u && n < (int)sizeof(tmp));

    /* 再正着写回去, 每 3 位插一个逗号 */
    while (n > 0 && (size_t)(i + 1) < buf_size)
    {
        buf[i++] = tmp[--n];

        if (n > 0 && (n % 3) == 0 && (size_t)(i + 1) < buf_size)
        {
            buf[i++] = ',';
        }
    }

    buf[i] = '\0';

    return buf;
}

/**
 * @brief   设置环形进度
 * @param   ring  : 环形对象
 * @param   value : 当前值
 * @param   max   : 最大值(<=0 时按 100 处理)
 * @retval  无
 */
void ui_ring_set(lv_obj_t *ring, int32_t value, int32_t max)
{
    if (ring == NULL) return;
    if (max <= 0) max = 100;
    if (value < 0) value = 0;
    if (value > max) value = max;

    lv_arc_set_range(ring, 0, max);
    lv_arc_set_value(ring, value);
}

