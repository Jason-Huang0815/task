#include "driver/step_detector.h"

#include <cmath>

namespace hb {

StepDetector::StepDetector(const StepParams& params) : m_p(params) {
    if (m_p.fs <= 0.0f) {
        m_p.fs = 50.0f;
    }
    if (m_p.gate < 1) {
        m_p.gate = 1;
    }
    if (m_p.gate > kMaxPending) {
        m_p.gate = kMaxPending;
    }
}

float StepDetector::windowStat(float& mean) const {
    /* 只统计最近 win 个样本；窗口未填满时用实际样本数 */
    int want = static_cast<int>(m_p.winSec * m_p.fs);
    if (want < 2) {
        want = 2;
    }
    const int n = (m_count < want) ? m_count : want;

    float sum = 0.0f;
    for (int i = 0; i < n; ++i) {
        const int idx = ((m_head - 1 - i) % kMaxWin + kMaxWin) % kMaxWin;
        sum += m_win[idx];
    }
    mean = (n > 0) ? sum / static_cast<float>(n) : 0.0f;

    float var = 0.0f;
    for (int i = 0; i < n; ++i) {
        const int idx = ((m_head - 1 - i) % kMaxWin + kMaxWin) % kMaxWin;
        const float d = m_win[idx] - mean;
        var += d * d;
    }
    return (n > 0) ? std::sqrt(var / static_cast<float>(n)) : 0.0f;
}

void StepDetector::commit(float t) {
    ++m_steps;

    const float dt = t - m_lastCommitT;
    if (m_lastCommitT > -1e8f && dt >= m_p.minInterval && dt <= m_p.maxInterval) {
        m_sumInterval += dt;
        ++m_intervalCount;
        const float avg = m_sumInterval / static_cast<float>(m_intervalCount);
        m_cadence = (avg > 1e-3f) ? 60.0f / avg : 0.0f;
    }
    m_lastCommitT = t;
}

void StepDetector::endBurst() {
    if (m_pendingCount > 0) {
        m_stats.isolated += static_cast<uint32_t>(m_pendingCount);
        m_pendingCount = 0;
    }
    m_burst = false;
}

void StepDetector::muteFrom(float tSec) {
    if (m_p.muteSec > 0.0f) {
        m_muteUntil = tSec + m_p.muteSec;
    }
}

bool StepDetector::update(float tSec, float ax, float ay, float az) {
    /* ① 低通 SVM */
    const float svm = std::sqrt(ax * ax + ay * ay + az * az);
    const float alpha = 1.0f - std::exp(-1.0f / (m_p.lpSec * m_p.fs));
    m_lp += alpha * (svm - m_lp);

    m_win[m_head] = m_lp;
    m_head = (m_head + 1) % kMaxWin;
    if (m_count < kMaxWin) {
        ++m_count;
    }

    /* ② 动态阈值 */
    float mean = 0.0f;
    const float stddev = windowStat(mean);
    m_thr = mean + m_p.k * stddev;

    /* ③ 寻找峰谷 */
    if (m_lp > m_thr) {
        if (!m_inPeak) {
            m_inPeak = true;
            m_peak = m_lp;
        } else if (m_lp > m_peak) {
            m_peak = m_lp;
        }
        return false;
    }

    if (!m_inPeak) {
        if (m_lp < m_valley) {
            m_valley = m_lp;
        }
        return false;
    }

    /* 峰结束：得到峰谷差，进入判定链 */
    const float diff = m_peak - m_valley;
    const float dt = tSec - m_lastStepT;
    m_inPeak = false;
    m_valley = m_lp;

    if (diff < m_p.minDiff) {  /* ④ 幅度检查 */
        ++m_stats.lowDiff;
        if (dt > m_p.maxInterval) {
            endBurst();
        }
        return false;
    }
    if (dt < m_p.minInterval) {  /* ⑤ 间隔检查 */
        ++m_stats.tooShort;
        return false;
    }
    if (tSec < m_muteUntil) {  /* 马达屏蔽 */
        ++m_stats.muted;
        return false;
    }

    const bool newBout = (dt > m_p.maxInterval);
    if (newBout) {
        ++m_stats.tooLong;
        endBurst();
    }

    /* ⑥ 连续步门槛 */
    if (m_burst) {
        m_lastStepT = tSec;
        commit(tSec);
        return true;
    }

    m_pending[m_pendingCount++] = tSec;
    m_lastStepT = tSec;

    if (m_pendingCount >= m_p.gate) {
        m_burst = true;
        for (int i = 0; i < m_pendingCount; ++i) {
            commit(m_pending[i]);
        }
        m_pendingCount = 0;
        return true;
    }
    return false;
}

}  // namespace hb