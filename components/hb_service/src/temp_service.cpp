#include "service/temp_service.h"

namespace hb {

void TempService::reset() {
    for (int i = 0; i < kWindow; ++i) {
        m_window[i] = 0.0f;
    }
    m_count = 0;
    m_index = 0;
    m_badStreak = 0;
    m_valid = false;
    m_celsius = 0.0f;
    m_x100 = 0;
}

void TempService::recompute() {
    float sum = 0.0f;
    for (int i = 0; i < m_count; ++i) {
        sum += m_window[i];
    }
    m_celsius = sum / static_cast<float>(m_count);
    m_x100 = temp::celsiusToX100(m_celsius);
    m_valid = true;
}

void TempService::push(float celsius, bool ok) {
    if (!ok || !temp::isPlausibleCelsius(celsius)) {
        // 迟滞：偶发一次坏读数不动窗口，连续坏到 kBadLimit 才整体作废。
        if (m_badStreak < kBadLimit) {
            ++m_badStreak;
        }
        if (m_badStreak >= kBadLimit) {
            reset();
            m_badStreak = kBadLimit;  // reset 会清零，这里重新置位以保持"仍然无效"
        }
        return;
    }

    m_badStreak = 0;
    m_window[m_index] = celsius;
    m_index = (m_index + 1) % kWindow;
    if (m_count < kWindow) {
        ++m_count;
    }
    recompute();
}

}  // namespace hb