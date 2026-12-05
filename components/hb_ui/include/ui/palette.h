#pragma once

#include <cstdint>

// 运行时调色板：颜色不再写死在 theme.h 里，而是由 6 套预设提供。
// 页面与控件只引用 Ink 令牌（语义色），切换配色时整屏重建即可换肤。

namespace hb::ui {

/// 预设配色。Count 只用于计数与循环切换。
enum class PaletteId : uint8_t {
    Midnight = 0,  // 深夜青：默认，深蓝底 + 青绿强调
    Morandi,       // 莫兰迪暮色：灰粉、低饱和
    Cyber,         // 赛博紫：深紫底 + 霓虹紫
    Forest,        // 森林墨：墨绿底 + 薄荷绿
    Sand,          // 暖沙浅色：米底白卡（浅色主题）
    Naiwa,         // 奶娃：奶油底、苔绿强调与青蛙表盘
    Count,
};

/// 语义色令牌。页面只说"这是强调色/次要文字"，不关心具体十六进制值。
enum class Ink : uint8_t {
    Bg,          // 画布背景
    Card,        // 卡片底色
    CardBorder,  // 卡片描边与分隔线
    Text,        // 主文字
    Muted,       // 次要文字、禁用态
    Sport,       // 运动/正向强调（青绿系）
    Heart,       // 心率/警告/跌倒（红色系）
    Temp,        // 体温/久坐（琥珀系）
    OnAccent,    // 强调色底上的文字（按钮文字）
    Track,       // 圆环轨道、柱状图基线
    Mask,        // 弹窗遮罩（带透明度，见 maskOpa）
};

struct Palette {
    const char* name;
    bool dark;
    uint32_t bg;
    uint32_t card;
    uint32_t cardBorder;
    uint32_t text;
    uint32_t muted;
    uint32_t sport;
    uint32_t heart;
    uint32_t temp;
    uint32_t onAccent;
    uint32_t track;
    uint8_t maskOpa;  // 遮罩不透明度 0-255
};

const Palette& palette(PaletteId id);
const Palette& currentPalette();
PaletteId currentPaletteId();
void setPalette(PaletteId id);
PaletteId nextPalette(PaletteId id);
const char* paletteName(PaletteId id);

/// 把令牌解析成当前调色板的颜色值。
uint32_t ink(Ink token);

}  // namespace hb::ui
