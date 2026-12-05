#pragma once

// TMP117 的量纲约定集中放在 hb_common：
// 驱动、服务、主机测试引用同一份常数，避免"换算公式写两遍、改一处漏一处"。
//
// 参考：传感器资料 38_tmp117 的《接线与验证说明》第 6.1 节。
//   温度(℃)  = 原始值(16 位有符号) × 0.0078125
//   原始值    = 温度(℃) / 0.0078125
//   心算锚点：25 ℃ ≈ 3200，100 ℃ = 12800，-55 ℃ = -7040
//
// 本文件是纯头文件，不依赖 esp_* / lvgl，可在主机侧单测。

#include <cstdint>

namespace hb {
namespace temp {

/// 1 LSB = 2^-7 ℃ = 7.8125 m℃
constexpr float kLsbCelsius = 0.0078125f;

/// 温度寄存器复位默认值，含义是"还没有完成一次有效转换"。
/// 直接换算会得到 -256 ℃，所以必须单独判掉，不能当温度显示。
constexpr int16_t kInvalidRaw = -32768;  // 0x8000

/// TMP117 量程 -55 ~ +150 ℃，超出这个范围一定是换算或配置错了。
constexpr float kMinPlausibleC = -55.0f;
constexpr float kMaxPlausibleC = 150.0f;

/// 原始值 -> 摄氏度
inline float rawToCelsius(int16_t raw) { return static_cast<float>(raw) * kLsbCelsius; }

/// 摄氏度 -> 原始值（四舍五入，远离零）
inline int16_t celsiusToRaw(float celsius) {
    const float scaled = celsius / kLsbCelsius;
    return static_cast<int16_t>(scaled >= 0.0f ? scaled + 0.5f : scaled - 0.5f);
}

/// 摄氏度 -> 摄氏度×100（界面 Model 用的定标），四舍五入
inline int16_t celsiusToX100(float celsius) {
    const float scaled = celsius * 100.0f;
    return static_cast<int16_t>(scaled >= 0.0f ? scaled + 0.5f : scaled - 0.5f);
}

/// 是不是有效读数（排除 0x8000）
inline bool isValidRaw(int16_t raw) { return raw != kInvalidRaw; }

/// 读数是否落在物理量程内
inline bool isPlausibleCelsius(float celsius) {
    return celsius >= kMinPlausibleC && celsius <= kMaxPlausibleC;
}

}  // namespace temp
}  // namespace hb