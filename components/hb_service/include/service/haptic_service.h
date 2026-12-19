#pragma once

#include <cstdint>
#include <mutex>

#include "common/settings.h"

namespace hb {

/// 马达输出的最小接口。实现由装配层注入，因此本服务可在主机上测试。
class HapticOutput {
public:
    virtual ~HapticOutput() = default;

    /// 按占空比强度(0–100%)振动指定时长；不阻塞调用者。
    virtual void pulse(uint8_t percent, uint32_t durationMs) = 0;
    /// 立即停振，并取消尚未到期的脉冲。
    virtual void stop() = 0;
};

/// 震动策略：设置页反馈、开机自检、久坐提醒节奏。
///
/// 只负责决定何时、以什么强度振动；具体 PWM、定时停止由 HapticOutput 实现。
/// 设置页与主循环可能从不同任务调用，所有入口用同一把锁串行化。
class HapticService {
public:
    static constexpr int kMaxLevel = 3;
    static constexpr uint32_t kFeedbackMs = 150;
    static constexpr uint32_t kSelfTestMs = 300;
    static constexpr uint32_t kAlertPulseMs = 250;
    static constexpr uint32_t kAlertGapMs = 150;
    static constexpr uint32_t kAlertRestMs = 1800;
    static constexpr uint8_t kAlertPulsesPerBurst = 2;

    explicit HapticService(const Settings& settings, HapticOutput* output = nullptr);

    /// 总项目档位 0–3 → PWM 占空比 0/35/70/100%。越界值自动夹紧。
    static uint8_t percentForLevel(int level);

    /// 用户每次实际改档后的手感反馈；0 档会立即停振。
    void preview();
    /// 上电自检：全速振 300 ms。
    void selfTest();

    /// 主循环把久坐状态同步进来。true 且刚进入时启动提醒，false 时立即停振。
    void syncAlerting(bool alerting, uint32_t nowMs);
    /// 主循环周期调用，推进提醒节奏：双脉冲后停顿，提醒期间循环。
    void poll(uint32_t nowMs);

    bool alerting() const;

private:
    const Settings& m_settings;
    HapticOutput* m_output;
    mutable std::mutex m_mutex;
    bool m_alerting = false;
    uint8_t m_pulsesLeft = 0;
    uint32_t m_nextPulseMs = 0;
};

}  // namespace hb
