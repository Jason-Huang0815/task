#pragma once

#include <cstdint>

#include "common/temp_scale.h"

namespace hb {

/// 体温读数整形：把 TMP117 的原始温度变成屏幕上该显示的那一个数。
///
/// 这是纯逻辑（不 include esp_* / lvgl / driver/），所以能在主机侧跑单测
/// （tests/host/test_temp.cpp），符合 ADR-001 / ADR-003 的"服务层无 IDF 依赖"。
///
/// 它负责三件驱动不该管的事：
/// 1. 滑动平均——压掉 0.0078 ℃ 级别的量化抖动，屏幕不至于末位乱跳；
/// 2. 迟滞——单次读失败或一次越界不让屏幕立刻变成 "--"，连续 3 次才判无效；
/// 3. 定标——输出 ℃×100，与 ui::Model.tempX100 同一单位。
class TempService {
public:
    /// 滑动平均窗口点数。采样 5 Hz 时约等于 1 秒更新一次屏幕。
    static constexpr int kWindow = 5;
    /// 连续多少次坏读数才判为无效。
    static constexpr int kBadLimit = 3;

    /// 清空窗口与状态（重新初始化传感器后调用）。
    void reset();

    /// 喂一个读数：ok=false 表示 I2C 读失败、读到 0x8000 或超出 -55~150 ℃。
    void push(float celsius, bool ok);

    /// 平滑后是否还有效。
    bool valid() const { return m_valid; }

    /// 平滑后的温度，℃×100（2538 表示 25.38 ℃）。
    int16_t celsiusX100() const { return m_x100; }

    /// 平滑后的温度，℃。
    float celsius() const { return m_celsius; }

    /// 窗口里当前有几个有效样本（0~kWindow）。
    int sampleCount() const { return m_count; }

private:
    void recompute();

    float m_window[kWindow] = {};
    int m_count = 0;
    int m_index = 0;
    int m_badStreak = 0;
    bool m_valid = false;
    float m_celsius = 0.0f;
    int16_t m_x100 = 0;
};

}  // namespace hb