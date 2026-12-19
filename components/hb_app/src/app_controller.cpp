#include "app/app_controller.h"

#if defined(ESP_PLATFORM)
#include "esp_log.h"
#endif

namespace hb {
namespace {
#if defined(ESP_PLATFORM)
const char* kTag = "app";
#endif
constexpr int64_t kMinuteUs = 60LL * 1000000LL;

bool quietHour(int hour, int start, int end) {
    if (hour < 0 || hour > 23 || start < 0 || start > 23 || end < 0 || end > 23 ||
        start == end) {
        return false;
    }
    return start < end ? (hour >= start && hour < end) : (hour >= start || hour < end);
}
}  // namespace

AppController::AppController(EventBus& bus, HapticOutput* hapticOutput)
    : m_bus(bus),
      m_haptics(m_settings, hapticOutput),
      m_step(bus, m_settings),
      m_sedentary(bus, m_settings) {}

bool AppController::begin() {
    std::lock_guard<std::recursive_mutex> guard(m_stateMutex);
    // 当前硬件没有佩戴检测；通电后默认佩戴，未来接入戴脱检测后改由该输入控制。
    m_sedentary.setWorn(true);
    // 屏幕启动前自检一次。马达输出未接入时这里是空操作。
    m_haptics.selfTest();
#if defined(ESP_PLATFORM)
    ESP_LOGI(kTag, "service runtime ready");
#endif
    return true;
}

void AppController::tick(int64_t nowUs, uint32_t deviceSteps, int localHour) {
    std::lock_guard<std::recursive_mutex> guard(m_stateMutex);
    if (localHour >= 0) {
        m_sedentary.setQuiet(quietHour(localHour, m_settings.quietStartHour,
                                       m_settings.quietEndHour));
    }

    if (!m_clockStarted || nowUs < m_lastNowUs) {
        m_clockStarted = true;
        m_nextMinuteUs = nowUs + kMinuteUs;
    }
    m_lastNowUs = nowUs;

    // 板载计步器使用累计值。复位后变小，按新一轮重新计算增量。
    if (deviceSteps < m_deviceSteps) {
        m_deviceSteps = 0;
    }
    const uint32_t delta = deviceSteps - m_deviceSteps;
    m_deviceSteps = deviceSteps;
    if (delta > 0) {
        m_sedentary.onStep(static_cast<int>(delta), nowUs);
    }
    m_step.observeBoardSteps(deviceSteps, nowUs);

    // 追平错过的整分钟；时间戳用计划触发点，避免主循环偶尔阻塞改变计时。
    while (nowUs >= m_nextMinuteUs) {
        m_sedentary.onMinuteTick(m_nextMinuteUs);
        m_nextMinuteUs += kMinuteUs;
    }

    const uint32_t nowMs = static_cast<uint32_t>(nowUs / 1000);
    m_haptics.syncAlerting(m_sedentary.isAlerting(), nowMs);
    m_haptics.poll(nowMs);
}

}  // namespace hb
