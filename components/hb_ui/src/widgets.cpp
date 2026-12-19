#include "ui/widgets.h"

#include "ui/fonts.h"
#include "ui/theme.h"

#include <cstring>

// 控件工厂实现：所有对象都挂到 parent，坐标是 parent 内的绝对坐标。
// 样式一律逐项设置，不定义全局 lv_style_t，页面之间互不影响。

namespace hb::ui {
namespace {

/// 统一去掉主题默认样式，避免不同 app 主题下边框/内边距不一致。
void stripDefaultStyle(lv_obj_t* obj) {
    lv_obj_remove_style(obj, nullptr, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

}  // namespace

lv_obj_t* makeCard(lv_obj_t* parent, int x, int y, int w, int h) {
    if (parent == nullptr) {
        return nullptr;
    }
    lv_obj_t* card = lv_obj_create(parent);
    if (card == nullptr) {
        return nullptr;
    }
    stripDefaultStyle(card);
    lv_obj_set_size(card, w, h);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_style_radius(card, kCardRadiusPx, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(ink(Ink::Card)), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(ink(Ink::CardBorder)), 0);
    return card;
}

lv_obj_t* makeLabel(lv_obj_t* parent, const char* text, const lv_font_t* font, Ink color, int x,
                    int y) {
    if (parent == nullptr) {
        return nullptr;
    }
    lv_obj_t* label = lv_label_create(parent);
    if (label == nullptr) {
        return nullptr;
    }
    lv_obj_remove_style(label, nullptr, 0);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_style_pad_all(label, 0, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
    lv_label_set_text(label, text != nullptr ? text : "");
    lv_obj_set_style_text_font(label, font != nullptr ? font : LV_FONT_DEFAULT, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(ink(color)), 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_LEFT, 0);
    return label;
}

lv_obj_t* makeValue(lv_obj_t* parent, const lv_font_t* font, Ink color, int x, int y) {
    return makeLabel(parent, "", font, color, x, y);
}

lv_obj_t* makeButton(lv_obj_t* parent, int x, int y, int w, int h, const char* text,
                     Ink bgColor, Ink textColor) {
    if (parent == nullptr) {
        return nullptr;
    }
    lv_obj_t* button = lv_button_create(parent);
    if (button == nullptr) {
        return nullptr;
    }
    stripDefaultStyle(button);
    lv_obj_set_size(button, w, h);
    lv_obj_set_pos(button, x, y);
    lv_obj_set_style_radius(button, kButtonRadiusPx, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(ink(bgColor)), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);

    // 默认深色字配亮底；深色底按钮由调用方传 textColor = Ink::Text。
    lv_obj_t* label = makeLabel(button, text, bodyFont(), textColor, 0, (h - kBodyPx) / 2);
    if (label != nullptr) {
        lv_obj_set_width(label, w);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    }
    return button;
}

lv_obj_t* makeGhostButton(lv_obj_t* parent, int x, int y, int w, int h, const char* text,
                          Ink borderColor, Ink textColor) {
    lv_obj_t* button = lv_obj_create(parent);
    if (button == nullptr) {
        return nullptr;
    }
    lv_obj_remove_style(button, nullptr, 0);
    lv_obj_set_pos(button, x, y);
    lv_obj_set_size(button, w, h);
    lv_obj_set_style_radius(button, 10, 0);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(ink(borderColor)), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* label = lv_label_create(button);
    if (label != nullptr) {
        lv_label_set_text(label, text);
        lv_obj_set_style_text_font(label, bodyFont(), 0);
        lv_obj_set_style_text_color(label, lv_color_hex(ink(textColor)), 0);
        lv_obj_align(label, LV_ALIGN_CENTER, 0, 0);
    }
    return button;
}

lv_obj_t* makeArc(lv_obj_t* parent, int x, int y, int size, int thickness, Ink color,
                  Ink trackColor) {
    if (parent == nullptr) {
        return nullptr;
    }
    lv_obj_t* arc = lv_arc_create(parent);
    if (arc == nullptr) {
        return nullptr;
    }
    stripDefaultStyle(arc);
    lv_obj_set_size(arc, size, size);
    lv_obj_set_pos(arc, x, y);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_arc_width(arc, thickness, 0);    // 前景弧
    lv_obj_set_style_arc_color(arc, lv_color_hex(ink(color)), 0);
    lv_obj_set_style_arc_width(arc, thickness, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(ink(trackColor)), LV_PART_MAIN);
    lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);  // 去掉可拖拽圆点
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);

    lv_arc_set_bg_angles(arc, 0, 360);  // 整圈细环，进度从 12 点顺时针填充
    lv_arc_set_rotation(arc, 0);
    lv_arc_set_range(arc, 0, 100);
    lv_arc_set_value(arc, 0);
    return arc;
}

lv_obj_t* makeBar(lv_obj_t* parent, int x, int y, int w, int h, Ink color) {
    if (parent == nullptr) {
        return nullptr;
    }
    lv_obj_t* bar = lv_obj_create(parent);
    if (bar == nullptr) {
        return nullptr;
    }
    stripDefaultStyle(bar);
    lv_obj_set_pos(bar, x, y);
    lv_obj_set_size(bar, w, h);
    lv_obj_set_style_radius(bar, w > 0 ? w / 2 : 0, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(ink(color)), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    return bar;
}

void setText(lv_obj_t* label, const char* text) {
    if (label == nullptr) {
        return;
    }
    const char* next = text != nullptr ? text : "";
    const char* current = lv_label_get_text(label);
    if (current != nullptr && std::strcmp(current, next) == 0) {
        return;
    }
    lv_label_set_text(label, next);
}

void setColor(lv_obj_t* obj, Ink color) {
    if (obj == nullptr) {
        return;
    }
    const lv_color_t wanted = lv_color_hex(ink(color));
    if (lv_color_eq(lv_obj_get_style_bg_color(obj, LV_PART_MAIN), wanted)) {
        return;
    }
    lv_obj_set_style_bg_color(obj, wanted, 0);
}

void setVisible(lv_obj_t* obj, bool visible) {
    if (obj == nullptr) {
        return;
    }
    const bool hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (visible != hidden) {
        return;
    }
    if (visible) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

void setArcPercent(lv_obj_t* arc, int percent) {
    if (arc == nullptr) {
        return;
    }
    if (percent < 0) {
        percent = 0;
    }
    if (percent > 100) {
        percent = 100;
    }
    if (lv_arc_get_value(arc) == percent) {
        return;
    }
    lv_arc_set_value(arc, percent);
}

}  // namespace hb::ui

namespace hb::ui {

lv_obj_t* makeHairline(lv_obj_t* parent, int x, int y, int w, Ink color) {
    lv_obj_t* line = lv_obj_create(parent);
    if (line == nullptr) {
        return nullptr;
    }
    lv_obj_remove_style(line, nullptr, 0);
    lv_obj_set_pos(line, x, y);
    lv_obj_set_size(line, w, kHairlinePx);
    lv_obj_set_style_bg_color(line, lv_color_hex(ink(color)), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(line, 0, 0);
    lv_obj_clear_flag(line, LV_OBJ_FLAG_SCROLLABLE);
    return line;
}

lv_obj_t* makeBattery(lv_obj_t* parent, int x, int y, Ink frame, Ink fill) {
    lv_obj_t* body = lv_obj_create(parent);
    if (body == nullptr) {
        return nullptr;
    }
    lv_obj_remove_style(body, nullptr, 0);
    lv_obj_set_pos(body, x, y);
    lv_obj_set_size(body, kBatteryW, kBatteryH);
    lv_obj_set_style_radius(body, 3, 0);
    lv_obj_set_style_border_width(body, 1, 0);
    lv_obj_set_style_border_color(body, lv_color_hex(ink(frame)), 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);

    // 右侧电极：一个 2×5 的小方块，贴着外框右边
    lv_obj_t* cap = lv_obj_create(parent);
    lv_obj_remove_style(cap, nullptr, 0);
    lv_obj_set_pos(cap, x + kBatteryW + 1, y + 3);
    lv_obj_set_size(cap, 2, 5);
    lv_obj_set_style_radius(cap, 1, 0);
    lv_obj_set_style_bg_color(cap, lv_color_hex(ink(frame)), 0);
    lv_obj_set_style_bg_opa(cap, LV_OPA_COVER, 0);
    lv_obj_clear_flag(cap, LV_OBJ_FLAG_SCROLLABLE);

    // 内部填充条：留 2 px 内边距
    lv_obj_t* bar = lv_obj_create(body);
    lv_obj_remove_style(bar, nullptr, 0);
    lv_obj_set_pos(bar, 2, 2);
    lv_obj_set_size(bar, kBatteryW - 4, kBatteryH - 4);
    lv_obj_set_style_radius(bar, 2, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(ink(fill)), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_user_data(body, bar);
    return body;
}

void setBatteryPercent(lv_obj_t* battery, int percent, Ink fill) {
    if (battery == nullptr) {
        return;
    }
    if (percent < 0) {
        percent = 0;
    }
    if (percent > 100) {
        percent = 100;
    }
    lv_obj_t* bar = static_cast<lv_obj_t*>(lv_obj_get_user_data(battery));
    if (bar == nullptr) {
        return;
    }
    const int full = kBatteryW - 4;
    int width = (full * percent) / 100;
    if (width < 1) {
        width = 1;
    }
    const lv_color_t wanted = lv_color_hex(ink(fill));
    if (lv_obj_get_style_width(bar, LV_PART_MAIN) == width &&
        lv_color_eq(lv_obj_get_style_bg_color(bar, LV_PART_MAIN), wanted)) {
        return;
    }
    lv_obj_set_width(bar, width);
    lv_obj_set_style_bg_color(bar, wanted, 0);
}

}  // namespace hb::ui
