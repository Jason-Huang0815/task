#pragma once

#include "lvgl.h"
#include "ui/theme.h"

// 通用控件工厂：卡片、文字、按钮、圆弧、竖条。
// 这里只使用 LVGL 9 的稳定 API，样式一律用 lv_obj_set_style_* 逐项设置，
// 不定义全局 lv_style_t，避免把主题耦合进页面。

namespace hb::ui {

/// 圆角卡片：底色 Ink::Card、1px 边框 Ink::CardBorder、无内边距。
lv_obj_t* makeCard(lv_obj_t* parent, int x, int y, int w, int h);

/// 普通文字（自带空指针保护，text 为空时写成空串）。
lv_obj_t* makeLabel(lv_obj_t* parent, const char* text, const lv_font_t* font, Ink color, int x,
                    int y);

/// 数值文字：先建空标签，数值由 refresh() 每秒写入。
lv_obj_t* makeValue(lv_obj_t* parent, const lv_font_t* font, Ink color, int x, int y);

/// 按钮：圆角 kButtonRadiusPx、无边框、文字居中。
/// textColor 默认深色（配青绿/琥珀等亮底），深色底按钮请显式传 Ink::Text。
lv_obj_t* makeButton(lv_obj_t* parent, int x, int y, int w, int h, const char* text,
                     Ink bgColor, Ink textColor = Ink::OnAccent);

/// 描边按钮：1 px 边框 + 透明底，用于次要操作（±、切换、取消）。
lv_obj_t* makeGhostButton(lv_obj_t* parent, int x, int y, int w, int h, const char* text,
                          Ink borderColor, Ink textColor);

/// 270° 目标环：去掉 knob，轨道色 trackColor，进度色 color，取值范围 0–100。
lv_obj_t* makeArc(lv_obj_t* parent, int x, int y, int size, int thickness, Ink color,
                  Ink trackColor);

/// 1 px 细分割线（无圆角、无边框），用于不需要卡片的分组。
lv_obj_t* makeHairline(lv_obj_t* parent, int x, int y, int w, Ink color);

/// 电量图标：外框 + 右侧电极 + 内部填充；返回外框根对象，配合 setBatteryPercent 刷新。
lv_obj_t* makeBattery(lv_obj_t* parent, int x, int y, Ink frame, Ink fill);

/// 刷新电量图标填充比例（0–100）与颜色（低电量传 Ink::Heart）。
void setBatteryPercent(lv_obj_t* battery, int percent, Ink fill);

/// 竖条（柱状图/波形/趋势图的基本单元），圆角 w/2。
lv_obj_t* makeBar(lv_obj_t* parent, int x, int y, int w, int h, Ink color);

/// 以下三个都对空指针安全，页面 refresh() 里可以放心调用。
void setText(lv_obj_t* label, const char* text);
void setColor(lv_obj_t* obj, Ink color);
void setVisible(lv_obj_t* obj, bool visible);

/// 设置圆弧百分比，输入会夹到 0–100。
void setArcPercent(lv_obj_t* arc, int percent);

}  // namespace hb::ui
