#include <vector>

#include "app/app_controller.h"
#include "framework.h"
#include "service/haptic_service.h"

using namespace hb;

namespace {

struct PulseCall {
    uint8_t percent;
    uint32_t durationMs;
};

class FakeHapticOutput final : public HapticOutput {
public:
    std::vector<PulseCall> pulses;
    int stops = 0;

    void pulse(uint8_t percent, uint32_t durationMs) override {
        pulses.push_back({percent, durationMs});
    }
    void stop() override { ++stops; }

    void clear() {
        pulses.clear();
        stops = 0;
    }
};

constexpr int64_t kMinuteUs = 60LL * 1000000LL;
constexpr int64_t kStartUs = 1000000LL;

void driveToAlert(AppController& app, int64_t startUs) {
    app.tick(startUs);
    for (int minute = 1; minute <= 45; ++minute) {
        app.tick(startUs + minute * kMinuteUs);
    }
}

}  // namespace

TEST_CASE(haptic_level_mapping_and_feedback) {
    Settings settings;
    FakeHapticOutput output;
    HapticService haptics(settings, &output);

    CHECK_EQ(HapticService::percentForLevel(-1), 0);
    CHECK_EQ(HapticService::percentForLevel(0), 0);
    CHECK_EQ(HapticService::percentForLevel(1), 35);
    CHECK_EQ(HapticService::percentForLevel(2), 70);
    CHECK_EQ(HapticService::percentForLevel(3), 100);
    CHECK_EQ(HapticService::percentForLevel(99), 100);

    settings.vibrationLevel = 1;
    haptics.preview();
    settings.vibrationLevel = 3;
    haptics.preview();
    CHECK_EQ(output.pulses.size(), 2u);
    CHECK_EQ(output.pulses[0].percent, 35);
    CHECK_EQ(output.pulses[0].durationMs, HapticService::kFeedbackMs);
    CHECK_EQ(output.pulses[1].percent, 100);
    CHECK_EQ(output.pulses[1].durationMs, HapticService::kFeedbackMs);

    settings.vibrationLevel = 0;
    haptics.preview();
    CHECK_EQ(output.pulses.size(), 2u);
    CHECK_EQ(output.stops, 1);

    output.clear();
    haptics.selfTest();
    CHECK_EQ(output.pulses.size(), 1u);
    CHECK_EQ(output.pulses[0].percent, 100);
    CHECK_EQ(output.pulses[0].durationMs, HapticService::kSelfTestMs);
}

TEST_CASE(haptic_alert_pattern_runs_and_stops) {
    Settings settings;
    FakeHapticOutput output;
    HapticService haptics(settings, &output);

    haptics.poll(0);
    CHECK_EQ(output.pulses.size(), 0u);

    haptics.syncAlerting(true, 0);
    haptics.poll(0);
    CHECK_EQ(output.pulses.size(), 1u);
    CHECK_EQ(output.pulses[0].percent, 70);
    CHECK_EQ(output.pulses[0].durationMs, 250u);

    haptics.poll(399);
    CHECK_EQ(output.pulses.size(), 1u);
    haptics.poll(400);
    CHECK_EQ(output.pulses.size(), 2u);
    CHECK_EQ(output.pulses[1].durationMs, 250u);

    haptics.poll(2449);
    CHECK_EQ(output.pulses.size(), 2u);
    haptics.poll(2450);
    CHECK_EQ(output.pulses.size(), 3u);
    CHECK_EQ(output.pulses[2].percent, 70);

    haptics.syncAlerting(false, 2450);
    CHECK_EQ(output.stops, 1);
    CHECK(!haptics.alerting());
    haptics.poll(10000);
    CHECK_EQ(output.pulses.size(), 3u);
    haptics.syncAlerting(false, 10020);
    CHECK_EQ(output.stops, 1);
}

TEST_CASE(haptic_alert_respects_zero_level) {
    Settings settings;
    settings.vibrationLevel = 0;
    FakeHapticOutput output;
    HapticService haptics(settings, &output);

    haptics.syncAlerting(true, 0);
    haptics.poll(0);
    CHECK_EQ(output.pulses.size(), 0u);
    CHECK_EQ(output.stops, 1);
    CHECK(haptics.alerting());

    settings.vibrationLevel = 1;
    haptics.poll(1800);
    CHECK_EQ(output.pulses.size(), 1u);
    CHECK_EQ(output.pulses[0].percent, 35);

    haptics.syncAlerting(false, 1800);
    CHECK_EQ(output.stops, 2);
}

TEST_CASE(app_controller_runs_sedentary_alert_and_haptics) {
    EventBus bus;
    Settings settings;
    FakeHapticOutput output;
    AppController app(bus, &output);

    int alerts = 0;
    bus.subscribe(EventType::Alert, [&](const Event& event) {
        if (event.alert == AlertKind::Sedentary) {
            ++alerts;
        }
    });

    CHECK(app.begin());
    CHECK(app.sedentaryService().state() == SitState::Active);
    CHECK_EQ(output.pulses.size(), 1u);
    CHECK_EQ(output.pulses[0].percent, 100);
    CHECK_EQ(output.pulses[0].durationMs, 300u);
    output.clear();

    driveToAlert(app, kStartUs);
    CHECK(app.sedentaryService().state() == SitState::Alerting);
    CHECK_EQ(app.sedentaryService().sittingMinutes(), 45);
    CHECK_EQ(alerts, 1);
    CHECK_EQ(output.pulses.size(), 1u);
    CHECK_EQ(output.pulses[0].percent, 70);
    CHECK_EQ(output.pulses[0].durationMs, 250u);

    const int64_t alertUs = kStartUs + 45 * kMinuteUs;
    app.tick(alertUs + 400000);
    CHECK_EQ(output.pulses.size(), 2u);
    CHECK_EQ(output.pulses[1].percent, 70);

    app.sedentaryService().onUserStandUp(alertUs + 400000);
    app.tick(alertUs + 400000);
    CHECK(app.sedentaryService().state() == SitState::Active);
    CHECK_EQ(output.stops, 1);
    const size_t pulsesAtStandUp = output.pulses.size();
    app.tick(alertUs + 3000000);
    CHECK_EQ(output.pulses.size(), pulsesAtStandUp);
}

TEST_CASE(app_controller_steps_and_snooze_control_haptics) {
    EventBus bus;
    Settings settings;
    FakeHapticOutput output;
    AppController app(bus, &output);
    CHECK(app.begin());
    output.clear();
    int cleared = 0;
    bus.subscribe(EventType::AlertCleared, [&](const Event& event) {
        if (event.alert == AlertKind::Sedentary) {
            ++cleared;
        }
    });

    driveToAlert(app, kStartUs);
    const int64_t alertUs = kStartUs + 45 * kMinuteUs;
    const size_t pulsesAtAlert = output.pulses.size();

    app.tick(alertUs + kMinuteUs, 30);
    CHECK(app.sedentaryService().state() == SitState::Active);
    CHECK_EQ(output.stops, 1);
    CHECK_EQ(cleared, 1);
    CHECK_EQ(output.pulses.size(), pulsesAtAlert);
    app.tick(alertUs + 3 * kMinuteUs, 30);
    CHECK_EQ(output.pulses.size(), pulsesAtAlert);

    output.clear();
    const int64_t nextAlertStart = alertUs + 3 * kMinuteUs;
    app.tick(nextAlertStart);
    int64_t alertTime = nextAlertStart;
    // 30 步在随后 5 分钟活动窗口内有效，窗口过完后还要重新累积 45 分钟。
    for (int i = 0; i < 120 && app.sedentaryService().state() != SitState::Alerting; ++i) {
        alertTime += kMinuteUs;
        app.tick(alertTime);
    }
    CHECK(app.sedentaryService().state() == SitState::Alerting);
    CHECK(!output.pulses.empty());

    app.sedentaryService().onSnooze(alertTime);
    app.tick(alertTime);
    CHECK(app.sedentaryService().state() == SitState::Snoozed);
    CHECK_EQ(output.stops, 1);
    const size_t pulsesAtSnooze = output.pulses.size();

    app.tick(alertTime + settings.snoozeMin * kMinuteUs);
    CHECK(app.sedentaryService().state() == SitState::Alerting);
    CHECK_EQ(output.pulses.size(), pulsesAtSnooze + 1);
    CHECK_EQ(output.pulses.back().percent, 70);
}
