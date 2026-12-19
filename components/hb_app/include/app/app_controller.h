#pragma once

#include <mutex>

#include "common/settings.h"
#include "service/event_bus.h"
#include "service/haptic_service.h"
#include "service/sedentary_service.h"
#include "service/step_service.h"

namespace hb {

/// 外观类：统一初始化、事件路由与 tick。
/// 对应文档里的 HealthBand；页面栈在 P4 接入。
class AppController {
public:
    explicit AppController(EventBus& bus, HapticOutput* hapticOutput = nullptr);

    bool begin();
    /// 主循环调用。nowUs 为单调时钟；deviceSteps 为板载计步器的累计步数；
    /// localHour 为本地小时（0–23），-1 表示系统时间无效、不切换免打扰。
    void tick(int64_t nowUs, uint32_t deviceSteps = 0, int localHour = -1);

    StepService& stepService() { return m_step; }
    SedentaryService& sedentaryService() { return m_sedentary; }
    Settings& settings() { return m_settings; }
    HapticService& haptics() { return m_haptics; }
    /// 界面回调与主循环跨任务访问上面的状态时，必须持有这把锁。
    std::recursive_mutex& stateMutex() { return m_stateMutex; }

private:
    EventBus& m_bus;
    mutable std::recursive_mutex m_stateMutex;
    Settings m_settings;
    HapticService m_haptics;
    StepService m_step;
    SedentaryService m_sedentary;

    bool m_clockStarted = false;
    int64_t m_lastNowUs = 0;
    int64_t m_nextMinuteUs = 0;
    uint32_t m_deviceSteps = 0;
};

}  // namespace hb
