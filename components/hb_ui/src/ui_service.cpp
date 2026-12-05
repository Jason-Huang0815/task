#include "ui/ui_service.h"

#include <cstdio>

#include "ui/fonts.h"
#include "ui/lvgl_compat.h"
#include "ui/motion.h"
#include "ui/palette.h"
#include "ui/theme.h"
#include "ui/widgets.h"

// 界面门面实现：事件队列 -> 导航 -> 页面 -> 状态栏/页点/弹层。
// tick 全程持锁，保证与渲染任务（esp_lvgl_port）不并发碰 LVGL 对象。

namespace hb::ui {
namespace {

/// 简单的临界区守卫：Port 未注入时退化为不锁（主机仿真/单元测试）。
class ScopedLock {
public:
    explicit ScopedLock(const Port* port) : m_port(port) {
        if (m_port != nullptr && m_port->lock) {
            m_port->lock();
        }
    }
    ~ScopedLock() {
        if (m_port != nullptr && m_port->unlock) {
            m_port->unlock();
        }
    }
    ScopedLock(const ScopedLock&) = delete;
    ScopedLock& operator=(const ScopedLock&) = delete;

private:
    const Port* m_port;
};

}  // namespace

bool UiService::begin(lv_obj_t* statusHost, const UiConfig& config) {
    m_config = config;
    m_started = false;
    m_dialogVisible = false;
    m_dirty = true;
    m_nav.setLocked(false);
    m_nav.home();
    m_screens.begin();

    lv_obj_t* host = statusHost != nullptr ? statusHost : compat::activeScreen();
    attachChrome(host);
    if (m_statusBar == nullptr) {
        return false;
    }

    m_brightness = -1;  // 强制把默认亮度真正下发一次
    applyBrightness(config.brightnessDefaultPct);
    updateChrome(snapshot());
    syncDots(static_cast<int>(m_screens.active()), false);
    return true;
}

bool UiService::addScreen(Screen* screen) { return m_screens.add(screen); }

void UiService::start() {
    if (m_started) {
        return;
    }
    m_nav.home();
    showPage(PageId::Watch, false);
    m_started = true;
    m_dirty = true;
}

void UiService::tick(uint32_t nowMs) {
    ScopedLock guard(m_config.port);

    // 0) 触摸滑动的 GESTURE 回调只挂一次；indev 可能晚于 begin() 创建（仿真就是）。
    ensureGestureHook();

    // 1) 排空事件队列：键盘/告警/传感器事件都在这里进入界面层。
    hb::Event event;
    while (m_queue.pop(event)) {
        handleEvent(event, nowMs);
    }

    const Model snap = snapshot();

    updatePalette();

    // 2) 背光：模型里的亮度是产品设置；用户长按关屏（0）时不被覆盖。
    if (m_brightness > 0) {
        applyBrightness(static_cast<int>(snap.brightness));
    }

    // 3) 弹窗倒计时：每秒回调一次，归零后久坐自动按"稍后"处理。
    if (m_dialogVisible) {
        const int32_t remainMs = static_cast<int32_t>(m_alertDeadlineMs - nowMs);
        if (remainMs <= 0) {
            if (m_alertKind == hb::AlertKind::Sedentary && m_callbacks.snooze) {
                m_callbacks.snooze();
            }
            dismissAlert();
        } else {
            const int seconds = (remainMs + 999) / 1000;
            if (seconds != m_lastCountdown) {
                m_lastCountdown = seconds;
                if (m_callbacks.updateAlertCountdown) {
                    m_callbacks.updateAlertCountdown(seconds);
                }
            }
        }
    }

    // 4) 导航变化则切屏（切屏内部会重建状态栏、页点、弹层）。
    if (m_nav.current() != m_screens.active()) {
        showPage(m_nav.current(), true);
    }

    // 5) 每秒整页刷新一次；刚切屏/首帧则立刻刷新。
    if (m_dirty || nowMs - m_lastRefreshMs >= 1000u) {
        m_lastRefreshMs = nowMs;
        m_dirty = false;
        m_screens.refresh(snap);
        updateChrome(snap);
    }
}

void UiService::setModel(const Model& model) {
    std::lock_guard<std::mutex> guard(m_modelMutex);
    m_model = model;
}

Model UiService::snapshot() const {
    std::lock_guard<std::mutex> guard(m_modelMutex);
    return m_model;
}

bool UiService::requestPage(PageId id) {
    return m_screens.has(id) && m_nav.select(id);
}

void UiService::postEvent(const hb::Event& event) { m_queue.push(event); }

void UiService::setCallbacks(const UiCallbacks& callbacks) {
    std::lock_guard<std::mutex> guard(m_modelMutex);
    m_callbacks = callbacks;
}

void UiService::dismissAlert() {
    if (!m_dialogVisible) {
        return;
    }
    m_dialogVisible = false;
    m_alertKind = hb::AlertKind::None;
    m_lastCountdown = -1;
    m_nav.setLocked(false);
    if (m_dialogLayer != nullptr) {
        lv_obj_add_flag(m_dialogLayer, LV_OBJ_FLAG_HIDDEN);
    }
    if (m_callbacks.hideAlert) {
        m_callbacks.hideAlert();
    }
}

void UiService::handleEvent(const hb::Event& event, uint32_t nowMs) {
    Screen* screen = m_screens.activeScreen();
    if (screen != nullptr) {
        screen->onEvent(event);  // 页面可以先响应（例如弹出设置子项）
    }

    switch (event.type) {
        case hb::EventType::KeyShort:
            m_nav.next();
            break;
        case hb::EventType::KeyLong: {
            // 长按 = 开关屏幕：0 表示背光关，下一次长按恢复模型亮度。
            const int restore = static_cast<int>(snapshot().brightness);
            applyBrightness(m_brightness > 0 ? 0 : (restore > 0 ? restore : 80));
            break;
        }
        case hb::EventType::KeyVeryLong:
            m_nav.home();
            break;
        case hb::EventType::Alert:
            if (event.alert != hb::AlertKind::None) {
                openAlert(event.alert, event.value, nowMs);
            }
            break;
        case hb::EventType::UserStandUp:
        case hb::EventType::Snooze:
            if (m_alertKind == hb::AlertKind::Sedentary) {
                dismissAlert();
            }
            break;
        case hb::EventType::AlertTimeout:
            if (event.alert == m_alertKind) {
                dismissAlert();
            }
            break;
        default:
            break;
    }
}

void UiService::openAlert(hb::AlertKind kind, int value, uint32_t nowMs) {
    if (m_dialogLayer == nullptr) {
        return;
    }
    if (m_dialogVisible) {
        if (kind != hb::AlertKind::Fall || m_alertKind != hb::AlertKind::Sedentary) {
            return;
        }
        dismissAlert();
    }
    const int seconds = kind == hb::AlertKind::Fall ? kFallSec : kSnoozeSec;
    m_dialogVisible = true;
    m_alertKind = kind;
    m_alertDeadlineMs = nowMs + static_cast<uint32_t>(seconds) * 1000u;
    m_lastCountdown = seconds;
    lv_obj_remove_flag(m_dialogLayer, LV_OBJ_FLAG_HIDDEN);
    m_nav.setLocked(true);  // 弹窗期间按键不切页，避免误触打断提醒

    if (m_callbacks.showAlert) {
        m_callbacks.showAlert(kind, value);
    }
    if (m_callbacks.updateAlertCountdown) {
        m_callbacks.updateAlertCountdown(seconds);
    }
}

void UiService::showPage(PageId id, bool animate) {
    if (!m_screens.has(id)) {
        return;
    }
    if (m_screens.activeScreen() != nullptr && m_screens.active() == id) {
        return;
    }
    // 页面是独立 screen 对象，切换后旧屏上的状态栏/页点/弹层必须随旧屏销毁。
    detachChrome();
    m_screens.show(id, animate);
    Screen* screen = m_screens.activeScreen();
    attachChrome(screen != nullptr ? screen->screen() : nullptr);

    const Model snap = snapshot();
    updateChrome(snap);
    syncDots(static_cast<int>(m_screens.active()), animate);
    m_screens.refresh(snap);
    m_dirty = true;
}

void UiService::attachChrome(lv_obj_t* host) {
    if (host == nullptr || m_statusBar != nullptr) {
        return;
    }

    // 状态栏：时间 / 居中状态 / 电量图标 + 百分比；下沿一条 1 px 细线，不铺底色
    m_statusBar = lv_obj_create(host);
    lv_obj_remove_style(m_statusBar, nullptr, 0);
    lv_obj_set_pos(m_statusBar, 0, 0);
    lv_obj_set_size(m_statusBar, kScreenWidth, kStatusBarPx);
    lv_obj_set_style_bg_opa(m_statusBar, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(m_statusBar, 0, 0);
    lv_obj_set_style_radius(m_statusBar, 0, 0);
    lv_obj_set_style_pad_all(m_statusBar, 0, 0);
    lv_obj_remove_flag(m_statusBar, LV_OBJ_FLAG_SCROLLABLE);

    m_statusTime = makeLabel(m_statusBar, "--:--", bodyFont(), Ink::Text, kSafePx, 12);
    m_statusState = makeLabel(m_statusBar, "", textFont(), Ink::Muted, 0, 18);
    if (m_statusState != nullptr) {
        lv_obj_set_width(m_statusState, 320);
        lv_obj_set_style_text_align(m_statusState, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(m_statusState, LV_ALIGN_TOP_MID, 0, 15);
    }

    const int percentX = kScreenWidth - kSafePx - 46;
    m_statusBattery = makeLabel(m_statusBar, "", textFont(), Ink::Muted, percentX, 15);
    if (m_statusBattery != nullptr) {
        lv_obj_set_width(m_statusBattery, 46);
        lv_obj_set_style_text_align(m_statusBattery, LV_TEXT_ALIGN_RIGHT, 0);
    }
    m_statusBatteryIcon = makeBattery(m_statusBar, percentX - kBatteryW - 8, 17, Ink::Muted,
                                      Ink::Sport);
    makeHairline(m_statusBar, 0, kStatusBarPx - 1, kScreenWidth, Ink::CardBorder);

    // 页点栏：6 条短横（12×3），当前页是一条更长的滑块
    m_dotsBar = lv_obj_create(host);
    lv_obj_remove_style(m_dotsBar, nullptr, 0);
    lv_obj_set_pos(m_dotsBar, 0, kContentBottomPx);
    lv_obj_set_size(m_dotsBar, kScreenWidth, kDotsBarPx);
    lv_obj_set_style_bg_opa(m_dotsBar, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(m_dotsBar, 0, 0);
    lv_obj_set_style_pad_all(m_dotsBar, 0, 0);
    lv_obj_remove_flag(m_dotsBar, LV_OBJ_FLAG_SCROLLABLE);

    const int startX = (kScreenWidth - (kPageCount * kDotPitchPx - (kDotPitchPx - kDotDashW))) / 2;
    const int dotY = (kDotsBarPx - kDotPx) / 2;
    for (int i = 0; i < kPageCount; ++i) {
        m_dot[i] = makeBar(m_dotsBar, startX + i * kDotPitchPx, dotY, kDotDashW, kDotPx,
                           Ink::CardBorder);
        if (m_dot[i] != nullptr) {
            lv_obj_set_style_radius(m_dot[i], kDotPx / 2, 0);
        }
    }

    m_dotPill = makeBar(m_dotsBar, startX - (kDotPillW - kDotDashW) / 2, dotY, kDotPillW, kDotPx,
                        Ink::Sport);
    if (m_dotPill != nullptr) {
        lv_obj_set_style_radius(m_dotPill, kDotPx / 2, 0);
    }

    // 弹层：全屏、透明、默认隐藏；Dialog 由 hb_app 的 AlertOverlay 在其上创建
    m_dialogLayer = lv_obj_create(host);
    lv_obj_remove_style(m_dialogLayer, nullptr, 0);
    lv_obj_set_pos(m_dialogLayer, 0, 0);
    lv_obj_set_size(m_dialogLayer, kScreenWidth, kScreenHeight);
    lv_obj_set_style_bg_opa(m_dialogLayer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(m_dialogLayer, 0, 0);
    lv_obj_set_style_pad_all(m_dialogLayer, 0, 0);
    lv_obj_remove_flag(m_dialogLayer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(m_dialogLayer, LV_OBJ_FLAG_HIDDEN);
}

void UiService::detachChrome() {
    if (m_dialogVisible) {
        dismissAlert();  // 先让弹窗自己收尾，再删它所在的层
    }
    compat::deleteObj(m_dialogLayer);
    compat::deleteObj(m_dotsBar);
    compat::deleteObj(m_statusBar);
    m_dialogLayer = nullptr;
    m_dotsBar = nullptr;
    m_statusBar = nullptr;
    m_statusTime = nullptr;
    m_statusState = nullptr;
    m_statusBattery = nullptr;
    m_statusBatteryIcon = nullptr;
    for (int i = 0; i < kPageCount; ++i) {
        m_dot[i] = nullptr;
    }
    m_dotPill = nullptr;
}

void UiService::updateChrome(const Model& model) {
    char buffer[32];
    if (m_statusTime != nullptr && fmtClock(model.epochSec, buffer, sizeof(buffer))) {
        setText(m_statusTime, buffer);
    }
    if (m_statusState != nullptr) {
        if (!model.worn) {
            setText(m_statusState, "未佩戴");
        } else if ((model.sit == SitPhase::Sitting || model.sit == SitPhase::Snoozed) &&
                   fmtSitting(model.sittingMin, buffer, sizeof(buffer))) {
            char line[64];
            std::snprintf(line, sizeof(line), "久坐 %s 分钟", buffer);
            setText(m_statusState, line);
        } else {
            setText(m_statusState, sitPhaseText(model.sit));
        }
    }
    if (m_statusBattery != nullptr) {
        if (model.charging) {
            std::snprintf(buffer, sizeof(buffer), "充电");
        } else {
            std::snprintf(buffer, sizeof(buffer), "%u%%", static_cast<unsigned>(model.batteryPct));
        }
        setText(m_statusBattery, buffer);
    }
    if (m_statusBatteryIcon != nullptr) {
        const Ink fill = model.batteryPct <= 20 ? Ink::Heart : Ink::Sport;
        setBatteryPercent(m_statusBatteryIcon, model.batteryPct, fill);
    }
}

void UiService::syncDots(int index, bool animate) {
    if (index < 0 || index >= kPageCount) {
        return;
    }
    const int startX =
        (kScreenWidth - (kPageCount * kDotPitchPx - (kDotPitchPx - kDotDashW))) / 2;
    for (int i = 0; i < kPageCount; ++i) {
        if (m_dot[i] == nullptr) {
            continue;
        }
        // 当前页那一点被滑块盖住，保持低调，避免滑块两侧出现"毛边"
        setColor(m_dot[i], i == index ? Ink::Sport : Ink::CardBorder);
    }
    if (m_dotPill == nullptr) {
        return;
    }
    setColor(m_dotPill, Ink::Sport);
    const int targetX = startX + index * kDotPitchPx - (kDotPillW - kDotDashW) / 2;
    if (animate && m_started) {
        springToX(m_dotPill, targetX, kDotsAnimMs, Spring::Snappy);
    } else {
        lv_obj_set_x(m_dotPill, targetX);
    }
}

bool UiService::applyPalette(PaletteId id) {
    if (id >= PaletteId::Count || id == currentPaletteId() || m_dialogVisible) {
        return false;
    }
    m_pendingPalette = id;
    return true;
}

void UiService::updatePalette() {
    if (m_pendingPalette == PaletteId::Count || m_dialogVisible || !m_started) {
        return;
    }
    auto* display = lv_display_get_default();
    const Screen* current = m_screens.activeScreen();
    if (display == nullptr || current == nullptr ||
        lv_display_get_screen_active(display) != current->screen() ||
        lv_display_get_screen_prev(display) != nullptr) {
        return;
    }
    const PaletteId id = m_pendingPalette;
    m_pendingPalette = PaletteId::Count;
    if (!m_screens.recreateAll(id)) {
        return;
    }
    // 旧屏及其状态栏已被删除，先清空借用的控件指针。
    m_statusBar = nullptr;
    m_dotsBar = nullptr;
    m_dialogLayer = nullptr;
    Screen* active = m_screens.activeScreen();
    attachChrome(active != nullptr ? active->screen() : nullptr);
    const Model snap = snapshot();
    updateChrome(snap);
    syncDots(static_cast<int>(m_screens.active()), false);
    m_screens.refresh(snap);
    m_dirty = true;
}

void UiService::applyBrightness(int pct) {
    if (pct < 0) {
        pct = 0;
    }
    if (pct > 100) {
        pct = 100;
    }
    if (pct == m_brightness) {
        return;  // 值没变就不动背光，避免每帧刷 I2C
    }
    m_brightness = pct;
    if (m_config.backlight != nullptr && m_config.backlight->setPct) {
        m_config.backlight->setPct(pct);
    }
}

// 触摸滑动切页。
// LVGL 9 的 indev 在内部判定为手势后，把 LV_EVENT_GESTURE 同时发给 indev 和
// 「按下对象的非冒泡祖先」（通常就是当前 screen）。所以挂在 indev 上最省事：
// 不依赖页面结构，也不用给六块 screen 各挂一遍回调。
// 只改 NavModel，真正的切屏交给下一次 tick —— 在输入回调里 lv_screen_load
// 会跟 LVGL 的输入处理打架（对象被删时尤其麻烦）。
void UiService::ensureGestureHook() {
    if (m_gestureHooked) {
        return;
    }
    lv_indev_t* indev = lv_indev_get_next(nullptr);
    while (indev != nullptr && lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER) {
        indev = lv_indev_get_next(indev);
    }
    if (indev == nullptr) {
        return;  // 还没创建输入设备，下一 tick 再试
    }
    lv_indev_add_event_cb(indev, &UiService::onGestureEvent, LV_EVENT_GESTURE, this);
    m_gestureHooked = true;
}

void UiService::onGestureEvent(lv_event_t* event) {
    UiService* self = static_cast<UiService*>(lv_event_get_user_data(event));
    if (self == nullptr || self->m_dialogVisible) {
        return;  // 弹窗期间禁止切页
    }
    lv_indev_t* indev = lv_indev_active();
    if (indev == nullptr) {
        return;
    }

    switch (lv_indev_get_gesture_dir(indev)) {
        case LV_DIR_LEFT:
            self->m_nav.next();  // 左滑=下一页
            break;
        case LV_DIR_RIGHT:
            self->m_nav.prev();  // 右滑=上一页
            break;
        default:
            return;  // 竖滑不切页
    }

    // 手指可能还在屏上：等抬起再恢复处理，避免滑动收尾时把落点上的按钮误点一下。
    lv_indev_wait_release(indev);
}

}  // namespace hb::ui
