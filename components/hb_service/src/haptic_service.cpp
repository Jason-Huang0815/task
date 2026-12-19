#include "service/haptic_service.h"

namespace hb {

HapticService::HapticService(const Settings& settings, HapticOutput* output)
    : m_settings(settings), m_output(output) {}

uint8_t HapticService::percentForLevel(int level) {
    static constexpr uint8_t kPercent[] = {0, 35, 70, 100};
    if (level <= 0) {
        return kPercent[0];
    }
    if (level >= kMaxLevel) {
        return kPercent[kMaxLevel];
    }
    return kPercent[level];
}

void HapticService::preview() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_output == nullptr) {
        return;
    }
    const uint8_t percent = percentForLevel(m_settings.vibrationLevel);
    if (percent == 0) {
        m_output->stop();
    } else {
        m_output->pulse(percent, kFeedbackMs);
    }
}

void HapticService::selfTest() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_output != nullptr) {
        m_output->pulse(100, kSelfTestMs);
    }
}

void HapticService::syncAlerting(bool alerting, uint32_t nowMs) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!alerting) {
        if (m_alerting) {
            m_alerting = false;
            m_pulsesLeft = 0;
            if (m_output != nullptr) {
                m_output->stop();
            }
        }
        return;
    }
    if (m_alerting) {
        return;
    }
    m_alerting = true;
    m_pulsesLeft = kAlertPulsesPerBurst;
    m_nextPulseMs = nowMs;
}

void HapticService::poll(uint32_t nowMs) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_alerting) {
        return;
    }
    if (static_cast<int32_t>(nowMs - m_nextPulseMs) < 0) {
        return;
    }

    const uint8_t percent = percentForLevel(m_settings.vibrationLevel);
    if (percent == 0) {
        if (m_output != nullptr) {
            m_output->stop();
        }
        m_nextPulseMs = nowMs + kAlertRestMs;
        return;
    }

    if (m_pulsesLeft == 0) {
        m_pulsesLeft = kAlertPulsesPerBurst;
    }
    --m_pulsesLeft;
    if (m_output != nullptr) {
        m_output->pulse(percent, kAlertPulseMs);
    }
    const uint32_t gapMs = m_pulsesLeft > 0 ? kAlertGapMs : kAlertRestMs;
    m_nextPulseMs = nowMs + kAlertPulseMs + gapMs;
}

bool HapticService::alerting() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_alerting;
}

}  // namespace hb
