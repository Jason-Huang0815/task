#pragma once

#include <cstdint>

#include "ui/palette.h"

// 界面设计令牌：尺寸、间距、字号、动画与弹窗时长集中在这里。
// 颜色不在这里——那部分交给 palette.h 的运行时调色板（Ink 令牌 + 5 套预设）。

namespace hb::ui {

// 画布（ATK-MD0430R-800480，见 display_config.h）
constexpr int kScreenWidth = 800;
constexpr int kScreenHeight = 480;

// 排版
constexpr int kTitlePx = 26;
constexpr int kBodyPx = 18;
constexpr int kCaptionPx = 14;
constexpr int kValueMinPx = 40;
constexpr int kValueMaxPx = 112;

// 间距刻度：4 的倍数，页面里只允许用这四个值 + 0
constexpr int kSpace1 = 8;
constexpr int kSpace2 = 12;
constexpr int kSpace3 = 16;
constexpr int kSpace4 = 24;

// 触摸目标与按钮
constexpr int kTouchTargetPx = 48;
constexpr int kButtonHeightPx = 52;
constexpr int kButtonRadiusPx = 26;

// 布局
constexpr int kSafePx = 24;        // 安全区
constexpr int kCardRadiusPx = 16;  // 卡片圆角
constexpr int kHairlinePx = 1;     // 分割线粗细
constexpr int kBatteryW = 26;      // 电量图标宽
constexpr int kBatteryH = 12;      // 电量图标高
constexpr int kCardPadPx = 20;     // 卡片内边距
constexpr int kCardGapPx = 16;     // 卡片间距
constexpr int kStatusBarPx = 48;   // 顶部状态栏高度
constexpr int kDotsBarPx = 40;     // 底部页点区高度
constexpr int kDotPx = 3;          // 页点高度（短横条）
constexpr int kDotGapPx = 10;      // 页点间距
constexpr int kDotDashW = 12;      // 非当前页短横宽度
constexpr int kDotPitchPx = 22;    // 页点步距（短横 + 间隙）
constexpr int kDotPillW = 26;      // 当前页滑块宽度

// 页面内容区：状态栏与页点区之间，页面不得越界
constexpr int kContentTopPx = kStatusBarPx + 1;  // 状态栏下沿有一条 1 px 细线
constexpr int kContentBottomPx = kScreenHeight - kDotsBarPx;

// 动画时长（弹簧动效在 motion.h 里，这里只放硬性时长）
constexpr int kPageAnimMs = 260;
constexpr int kScreenFadeMs = 160;
constexpr int kDialogAnimMs = 220;
constexpr int kDotsAnimMs = 220;
constexpr int kValueAnimMs = 420;
constexpr int kToastMs = 1500;

// 弹窗
constexpr int kSnoozeSec = 60;  // 久坐提醒 60 秒后自动稍后
constexpr int kFallSec = 15;    // 跌倒确认 15 秒倒计时

}  // namespace hb::ui
