#include "sim_harness.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace sim {
namespace {

uint32_t g_simTickMs = 0;
uint32_t simTickCallback() { return g_simTickMs; }

void flushCb(lv_display_t* disp, const lv_area_t* /*area*/, uint8_t* /*px*/) {
    // 全屏刷新模式：LVGL 直接画进 m_buffer，这里只需要“报告完成”。
    lv_display_flush_ready(disp);
}

void collectLabels(lv_obj_t* obj, std::string& out) {
    if (obj == nullptr) {
        return;
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char* text = lv_label_get_text(obj);
        if (text != nullptr && text[0] != '\0') {
            out += text;
            out += '\n';
        }
    }
    const uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count; ++i) {
        collectLabels(lv_obj_get_child(obj, i), out);
    }
}

bool subtreeHasText(lv_obj_t* obj, const char* needle) {
    if (obj == nullptr) {
        return false;
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char* text = lv_label_get_text(obj);
        if (text != nullptr && std::strstr(text, needle) != nullptr) {
            return true;
        }
    }
    const uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count; ++i) {
        if (subtreeHasText(lv_obj_get_child(obj, i), needle)) {
            return true;
        }
    }
    return false;
}

/// 自底向上找：最深的、可点击的、子树里含目标文字的普通对象。
lv_obj_t* findClickable(lv_obj_t* obj, const char* needle) {
    if (obj == nullptr) {
        return nullptr;
    }
    const uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count; ++i) {
        if (lv_obj_t* found = findClickable(lv_obj_get_child(obj, i), needle)) {
            return found;
        }
    }
    if (lv_obj_check_type(obj, &lv_label_class)) {
        return nullptr;
    }
    if (!lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE)) {
        return nullptr;
    }
    return subtreeHasText(obj, needle) ? obj : nullptr;
}

}  // namespace

std::string outputDir() {
    const char* env = std::getenv("SIM_OUT_DIR");
    return (env != nullptr && env[0] != '\0') ? std::string(env) : std::string("out");
}

bool ensureDir(const std::string& dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return !ec;
}

void Checks::expect(bool ok, const std::string& what) {
    ++m_total;
    if (!ok) {
        ++m_failed;
    }
    m_items.push_back({ok, what});
}

void Checks::dump(const char* title) const {
    std::printf("\n=== %s ===\n", title);
    for (const Item& item : m_items) {
        std::printf("  [%s] %s\n", item.ok ? "PASS" : "FAIL", item.what.c_str());
    }
    std::printf("--- %d checks, %d failed ---\n", m_total, m_failed);
}

Fixture::Fixture() : Fixture(nullptr) {}

Fixture::Fixture(lv_display_t* external)
    : m_settings(), m_bus(), m_steps(m_bus, m_settings), m_sedentary(m_bus, m_settings),
      m_bridge(m_bus, m_steps, m_sedentary, m_settings) {
    g_simTickMs = m_clock.nowMs();
    lv_tick_set_cb(simTickCallback);
    if (external != nullptr) {
        // 窗口模式：display 由 lv_windows_create_display 创建，刷新交给 lv_timer_handler
        m_display = external;
        m_ownsDisplay = false;
    } else {
        m_display = lv_display_create(kWidth, kHeight);
        if (m_display == nullptr) {
            std::printf("[sim] lv_display_create 失败\n");
            return;
        }
        m_buffer = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(kWidth) * kHeight * 4u));
        if (m_buffer == nullptr) {
            std::printf("[sim] 帧缓冲分配失败\n");
            return;
        }
        std::memset(m_buffer, 0, static_cast<size_t>(kWidth) * kHeight * 4u);

        lv_display_set_color_format(m_display, LV_COLOR_FORMAT_ARGB8888);
        lv_display_set_buffers(m_display, m_buffer, nullptr,
                               static_cast<uint32_t>(kWidth) * kHeight * 4u,
                               LV_DISPLAY_RENDER_MODE_FULL);
        lv_display_set_flush_cb(m_display, flushCb);
    }

    // 单线程：加锁是空操作。注意这两个对象必须活到 Fixture 析构，UiConfig 里存的是指针。
    m_backlightPort.setPct = [this](int pct) {
        m_backlight.lastPct = pct;
        ++m_backlight.pctCalls;
    };
    m_backlightPort.setPower = [this](bool on) {
        m_backlight.lastPower = on;
        ++m_backlight.powerCalls;
    };
    m_backlight.lastPct = m_settings.brightness;
    m_backlight.lastPower = true;

    m_pointer = lv_indev_create();
    if (!m_pointer) return;
    lv_indev_set_type(m_pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(m_pointer, m_display);
    lv_indev_set_user_data(m_pointer, &m_pointerState);
    lv_indev_set_read_cb(m_pointer, [](lv_indev_t* indev, lv_indev_data_t* data) {
        const auto& state = *static_cast<lv_indev_data_t*>(lv_indev_get_user_data(indev));
        data->point = state.point;
        data->state = state.state;
    });
    m_ok = m_bridge.begin(lv_screen_active(), m_port, m_backlightPort);
    // 真机上 AppController 订阅 EventBus 后把事件转给界面；仿真里由夹具代劳。
    // EventBus 按类型订阅，没有通配，所以这里把界面关心的事件都挂上。
    const hb::EventType forwarded[] = {
        hb::EventType::KeyShort,     hb::EventType::KeyLong,   hb::EventType::KeyVeryLong,
        hb::EventType::Alert,        hb::EventType::UserStandUp, hb::EventType::Snooze,
        hb::EventType::AlertTimeout, hb::EventType::WearChanged, hb::EventType::Step,
        hb::EventType::MinuteTick,
    };
    for (const hb::EventType type : forwarded) {
        m_subIds.push_back(m_bus.subscribe(type, [this](const hb::Event& event) {
            m_bridge.onEvent(event);
        }));
    }
    if (m_ok) step();
}

Fixture::~Fixture() {
    for (const int id : m_subIds) {
        m_bus.unsubscribe(id);
    }
    m_subIds.clear();
    if (m_pointer) lv_indev_delete(m_pointer);
    if (m_ownsDisplay && m_display) lv_display_delete(m_display);
    std::free(m_buffer);
    m_buffer = nullptr;
}

void Fixture::pump() {
    const uint32_t serviceSteps = m_steps.steps();
    const uint32_t steps = serviceSteps > UINT32_MAX - m_stepBonus
                               ? UINT32_MAX
                               : serviceSteps + m_stepBonus;
    m_bridge.tick(m_clock.nowMs(), steps, /*stepsAreDaily=*/true, m_hasOverride ? &m_override : nullptr);
}

void Fixture::step() {
    pump();
    lv_timer_handler();
    if (m_ownsDisplay) {
        lv_refr_now(m_display);
    }
}

void Fixture::advance(uint32_t ms) {
    while (ms != 0) {
        const uint32_t delta = ms > 16 ? 16 : ms;
        m_clock.advance(delta);
        g_simTickMs = m_clock.nowMs();
        pump();
        lv_timer_handler();
        ms -= delta;
    }
    if (m_ownsDisplay) lv_refr_now(m_display);
}

void Fixture::skipTime(uint32_t ms) {
    m_clock.advance(ms);
    g_simTickMs = m_clock.nowMs();
    step();
}

void Fixture::settle() {
    step();
    advance(640);
}

void Fixture::requestNumber(int number) {
    if (number >= 1 && number <= hb::ui::kPageCount) {
        m_bridge.ui().requestPage(hb::ui::NavModel::at(number - 1));
    }
}

void Fixture::publish(hb::EventType type, int32_t value, hb::AlertKind alert) {
    hb::Event event{};
    event.type = type;
    event.value = value;
    event.alert = alert;
    m_bus.publish(event);
}

void Fixture::addSteps(uint16_t count) {
    const uint32_t total = static_cast<uint32_t>(m_stepBonus) + count;
    m_stepBonus = static_cast<uint16_t>(total > UINT16_MAX ? UINT16_MAX : total);
    step();
}

void Fixture::clearModelOverride() {
    m_hasOverride = false;
}

void Fixture::setModel(const hb::ui::Model& model) {
    m_override = model;
    m_hasOverride = true;
    m_bridge.ui().setModel(m_override);
}

std::string Fixture::labels() const {
    std::string out;
    collectLabels(lv_screen_active(), out);
    collectLabels(const_cast<Fixture*>(this)->m_bridge.ui().dialogLayer(), out);
    return out;
}

bool Fixture::hasText(const char* needle) const {
    const std::string all = labels();
    return all.find(needle) != std::string::npos;
}

void Fixture::pointer(int x, int y, bool down) {
    m_pointerState.point = {x, y};
    m_pointerState.state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    lv_indev_read(m_pointer);
}

void Fixture::cancelPointer() {
    m_pointerState.state = LV_INDEV_STATE_RELEASED;
    lv_indev_reset(m_pointer, nullptr);
}

bool Fixture::click(const char* text) {
    lv_obj_t* target = findClickable(lv_screen_active(), text);
    if (target == nullptr) {
        target = findClickable(m_bridge.ui().dialogLayer(), text);
    }
    if (target == nullptr) {
        return false;
    }
    lv_obj_update_layout(target);
    lv_area_t rect{};
    lv_obj_get_coords(target, &rect);
    const int x = (rect.x1 + rect.x2) / 2;
    const int y = (rect.y1 + rect.y2) / 2;
    pointer(x, y, true);
    pointer(x, y, false);
    step();
    return true;
}

bool Fixture::capture(const std::string& name) {
    if (!m_buffer) return false;
    const std::string dir = outputDir();
    if (!ensureDir(dir)) return false;
    const std::string path = dir + "/" + name + ".png";
    return savePng(path.c_str(), m_buffer, kWidth, kHeight);
}

}  // namespace sim
