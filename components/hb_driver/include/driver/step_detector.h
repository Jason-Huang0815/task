#pragma once

#include <array>
#include <cstdint>

namespace hb {

/// 计步参数。
///
/// 默认值由 5×100 步实测标定（每组误差 ≤3 步，平均绝对误差 2.0 步），
/// 对应的算法描述与误差分析见第 08 课。
struct StepParams {
    float fs = 50.0f;           ///< 采样率 Hz
    float lpSec = 0.12f;        ///< SVM 低通时间常数 s
    float winSec = 1.0f;        ///< 动态阈值统计窗口 s
    float k = 1.0f;             ///< 阈值 = 窗口均值 + k × 窗口标准差
    float minDiff = 0.20f;      ///< 峰谷差下限 g
    float minInterval = 0.25f;  ///< 最短步间隔 s → 最快 240 步/分钟
    float maxInterval = 2.00f;  ///< 最长步间隔 s，超出即判定一段活动结束
    float muteSec = 0.0f;       ///< 马达震动屏蔽时长 s（0 = 不屏蔽）
    int gate = 3;               ///< 连续多少步才确认为"在走路"，用于丢弃孤立尖峰
};

/// 判定链各环节的拒绝计数，用于误差分析与调参。
struct StepStats {
    uint32_t lowDiff = 0;   ///< 峰谷差不足
    uint32_t tooShort = 0;  ///< 间隔小于 minInterval
    uint32_t tooLong = 0;   ///< 间隔超出 maxInterval（活动段起点）
    uint32_t muted = 0;     ///< 处于马达屏蔽窗口内
    uint32_t isolated = 0;  ///< 凑不满 gate 步而被丢弃的孤立事件
};

/// 计步判定：动态阈值 + 峰谷对 + 时间窗 + 干扰屏蔽 + 连续步门槛。
///
/// 判定链（每帧执行）：
///   ① 低通 SVM   √(ax²+ay²+az²) 经一阶低通，去掉高频抖动
///   ② 动态阈值   窗口均值 + k × 窗口标准差，随人与步速自适应
///   ③ 峰谷对     阈值上穿记为峰开始，回落后用 峰 - 谷 得到峰谷差
///   ④ 幅度检查   峰谷差 ≥ minDiff
///   ⑤ 间隔检查   minInterval < dt < maxInterval
///   ⑥ 连续门槛   连续 gate 步才确认为走路，孤立 1~2 步判为干扰
class StepDetector {
public:
    explicit StepDetector(const StepParams& params = StepParams());

    /// 喂入一帧加速度（单位 g）。tSec 为单调递增秒数。
    /// 返回 true 表示这一帧确认了新的一步。
    bool update(float tSec, float ax, float ay, float az);

    /// 让马达开始震动：从 tSec 起 muteSec 秒内不计步。
    void muteFrom(float tSec);

    int steps() const { return m_steps; }
    float cadence() const { return m_cadence; }  ///< 步/分钟，0 表示样本不足
    float threshold() const { return m_thr; }    ///< 最近一次动态阈值，便于观察
    const StepStats& stats() const { return m_stats; }
    const StepParams& params() const { return m_p; }

private:
    static constexpr int kMaxWin = 256;   ///< 窗口环形缓冲上限（4 s @ 50 Hz）
    static constexpr int kMaxPending = 8;

    void commit(float t);
    void endBurst();
    float windowStat(float& mean) const;

    StepParams m_p;
    StepStats m_stats;

    /* 低通与动态阈值窗口 */
    float m_lp = 0.0f;
    std::array<float, kMaxWin> m_win{};
    int m_count = 0;
    int m_head = 0;
    float m_thr = 0.0f;

    /* 峰谷状态机 */
    bool m_inPeak = false;
    float m_peak = 0.0f;
    float m_valley = 1e9f;
    float m_lastStepT = -1e9f;   ///< 最近一次候选步时刻（含未确认的）
    float m_muteUntil = -1e9f;

    /* 连续步门槛 */
    std::array<float, kMaxPending> m_pending{};
    int m_pendingCount = 0;
    bool m_burst = false;

    /* 输出与步频统计 */
    int m_steps = 0;
    float m_cadence = 0.0f;
    float m_lastCommitT = -1e9f;
    float m_sumInterval = 0.0f;
    int m_intervalCount = 0;
};

}  // namespace hb