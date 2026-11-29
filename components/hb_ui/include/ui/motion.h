#pragma once

#include <cstdint>

#include "lvgl.h"

// 弹簧动效：参考 lilt 的交互手感——所有位移/尺寸都用阻尼谐振子的解析解，
// 而不是固定缓动曲线。好处是没有状态、不占 RAM、帧率无关，设备与仿真同一套。
//
// 三条曲线：
//   Soft   临界阻尼（ζ=1.0），不回弹，适合数值滚动、退场
//   Snappy ζ=0.75，轻微回弹，适合页面切换、页点滑块
//   Pop    ζ=0.5，明显回弹，适合弹窗登场、按钮反馈

namespace hb::ui {

enum class Spring : uint8_t { Soft, Snappy, Pop };

/// LVGL 9 路径回调类型。
using PathCb = int32_t (*)(const lv_anim_t* a);

/// 取某条弹簧曲线的路径回调。
PathCb pathFor(Spring kind);

/// 把一条动画的路径设为指定弹簧（调用方仍需设置时长/起止值）。
void applySpring(lv_anim_t* a, Spring kind);

/// 从 fromX 滑到 0，同时透明度 0→100%。页面切换用。
void slideIn(lv_obj_t* obj, int fromX, uint32_t ms, Spring kind);

/// 以 (centerX, centerY) 为中心从 92% 缩放到 100%，透明度 0→100%。弹窗登场用。
void popIn(lv_obj_t* obj, int centerX, int centerY, int width, int height, uint32_t ms,
           Spring kind);

/// 反向缩放并淡出；动画结束后调用 onDone（可空），由调用方负责删除对象。
void popOut(lv_obj_t* obj, int centerX, int centerY, int width, int height, uint32_t ms,
            Spring kind, void (*onDone)(lv_anim_t*));

/// 数值滚动：把 label 从 from 滚到 to，格式串形如 "1234" 或 "%d 步"。
void countUp(lv_obj_t* label, const char* fmt, int from, int to, uint32_t ms, Spring kind);

/// 让对象的 x 从当前值弹到 targetX（页点滑块）。
void springToX(lv_obj_t* obj, int targetX, uint32_t ms, Spring kind);

}  // namespace hb::ui
