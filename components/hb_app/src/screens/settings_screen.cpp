#include "app/screens/settings_screen.h"

#include <cstdio>

#include "ui/fonts.h"
#include "ui/palette.h"
#include "ui/theme.h"
#include "ui/widgets.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

// 设置页实现：五行 752×64，单行内 [标题 | 数值 | ± 按钮]。
// 值改动立刻回显并回调；界面上限与 Settings 的取值范围保持一致。

namespace app {
namespace {

const char* const kRowNames[6] = {"亮度", "久坐阈值", "震动强度",
                                  "抬腕亮屏", "主题配色", "立即同步"};

constexpr int kFirstRowY = 56;
constexpr int kRowStepY = 62;
constexpr int kRowX = 48;
constexpr int kRowW = 704;
constexpr int kRowH = 56;
constexpr int kValueX = 356;
constexpr int kValueW = 200;
constexpr int kMinusX = 572;
constexpr int kPlusX = 628;
constexpr int kStepButtonW = 44;
constexpr int kStepButtonH = 40;
constexpr int kStepButtonY = 8;
constexpr int kSyncButtonW = 96;

int clampInt(int value, int low, int high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

}  // namespace

void SettingsScreen::onCreate(lv_obj_t* parent) {
    for (int row = 0; row < kRowCount; ++row) {
        const int y = kFirstRowY + row * kRowStepY;
        // 不铺卡片：只用一条 1 px 细线分隔，和表盘页保持同一种"纸面"气质。
        lv_obj_t* line = lv_obj_create(parent);
        lv_obj_remove_style(line, nullptr, 0);
        lv_obj_set_pos(line, kRowX, y);
        lv_obj_set_size(line, kRowW, kRowH);
        lv_obj_set_style_bg_opa(line, LV_OPA_TRANSP, 0);
        lv_obj_set_style_pad_all(line, 0, 0);
        lv_obj_clear_flag(line, LV_OBJ_FLAG_SCROLLABLE);
        ui::makeHairline(parent, kRowX, y + kRowH - 1, kRowW, ui::Ink::CardBorder);
        ui::makeLabel(line, kRowNames[row], ui::bodyFont(), ui::Ink::Text, 0, 18);
        m_value[row] = ui::makeValue(line, ui::bodyFont(), ui::Ink::Sport, kValueX, 18);
        lv_obj_set_width(m_value[row], kValueW);
        lv_obj_set_style_text_align(m_value[row], LV_TEXT_ALIGN_RIGHT, 0);

        if (row == kPalette) {
            // 配色行：一个"切换"按钮，值显示当前预设名；换肤由 UiService 重建界面完成。
            m_plus[row] = ui::makeGhostButton(line, kPlusX, kStepButtonY, kSyncButtonW,
                                              kStepButtonH, "切换", ui::Ink::CardBorder,
                                              ui::Ink::Sport);
            lv_obj_add_event_cb(m_plus[row], &SettingsScreen::onTapped, LV_EVENT_CLICKED, this);
            continue;
        }

        if (row == kSync) {
            // 同步行只给一个动作按钮，值由 fmtSync 决定（待同步/同步中/已同步）。
            m_plus[row] = ui::makeButton(line, kPlusX, kStepButtonY, kSyncButtonW, kStepButtonH,
                                         "同步", ui::Ink::Sport);
            lv_obj_add_event_cb(m_plus[row], &SettingsScreen::onTapped, LV_EVENT_CLICKED, this);
            continue;
        }

        m_minus[row] = ui::makeGhostButton(line, kMinusX, kStepButtonY, kStepButtonW, kStepButtonH,
                                           "-", ui::Ink::CardBorder, ui::Ink::Text);
        m_plus[row] = ui::makeGhostButton(line, kPlusX, kStepButtonY, kStepButtonW, kStepButtonH,
                                          "+", ui::Ink::CardBorder, ui::Ink::Sport);
        lv_obj_add_event_cb(m_minus[row], &SettingsScreen::onTapped, LV_EVENT_CLICKED, this);
        lv_obj_add_event_cb(m_plus[row], &SettingsScreen::onTapped, LV_EVENT_CLICKED, this);
    }
    updateLabels();
}

void SettingsScreen::setCallbacks(const ui::UiCallbacks& callbacks) { m_callbacks = callbacks; }

void SettingsScreen::onEvent(const hb::Event& event) { (void)event; }

void SettingsScreen::onTapped(lv_event_t* event) {
    SettingsScreen* self = static_cast<SettingsScreen*>(lv_event_get_user_data(event));
    if (self == nullptr) {
        return;
    }
    self->handleTap(static_cast<lv_obj_t*>(lv_event_get_target(event)));
}

void SettingsScreen::handleTap(lv_obj_t* target) {
    if (target == nullptr) {
        return;
    }
    if (target == m_plus[kPalette]) {
        if (m_callbacks.nextPalette) {
            m_callbacks.nextPalette();
        }
        return;
    }
    if (target == m_plus[kSync]) {
        if (m_callbacks.syncNow) {
            m_callbacks.syncNow();
        }
        return;
    }
    for (int row = 0; row < kSync; ++row) {
        if (target == m_minus[row]) {
            adjust(row, -1);
            return;
        }
        if (target == m_plus[row]) {
            adjust(row, +1);
            return;
        }
    }
}

void SettingsScreen::adjust(int row, int direction) {
    switch (row) {
        case kBrightness: {
            const int value = clampInt(m_amount[row] + direction * 10, 1, 100);
            m_amount[row] = value;
            if (m_callbacks.setBrightness) {
                m_callbacks.setBrightness(value);
            }
            break;
        }
        case kThreshold: {
            const int value = clampInt(m_amount[row] + direction * 5, 10, 120);
            m_amount[row] = value;
            if (m_callbacks.setThreshold) {
                m_callbacks.setThreshold(value);
            }
            break;
        }
        case kVibration: {
            const int value = clampInt(m_amount[row] + direction, 0, 3);
            m_amount[row] = value;
            if (m_callbacks.setVibration) {
                m_callbacks.setVibration(value);
            }
            break;
        }
        case kWrist: {
            m_wristOn = direction > 0;
            if (m_callbacks.setWristRaise) {
                m_callbacks.setWristRaise(m_wristOn);
            }
            break;
        }
        default:
            break;
    }
    updateLabels();
}

void SettingsScreen::updateLabels() {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%d%%", m_amount[kBrightness]);
    ui::setText(m_value[kBrightness], buffer);
    std::snprintf(buffer, sizeof(buffer), "%d 分钟", m_amount[kThreshold]);
    ui::setText(m_value[kThreshold], buffer);
    std::snprintf(buffer, sizeof(buffer), "%d 档", m_amount[kVibration]);
    ui::setText(m_value[kVibration], buffer);
    ui::setText(m_value[kWrist], m_wristOn ? "开" : "关");
    ui::setText(m_value[kPalette], ui::paletteName(ui::currentPaletteId()));
}

void SettingsScreen::refresh(const ui::Model& model) {
    m_amount[kBrightness] = model.brightness;
    m_amount[kThreshold] = model.thresholdMin;
    m_amount[kVibration] = model.vibrationLevel;
    m_wristOn = model.wristRaise;
    updateLabels();

    char buffer[32];
    if (ui::fmtSync(model.syncState, buffer, sizeof(buffer))) {
        ui::setText(m_value[kSync], buffer);
    }
}

}  // namespace app
