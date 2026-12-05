#include "app/screens/settings_screen.h"

#include <algorithm>
#include <cstdio>

#include "ui/fonts.h"
#include "ui/palette.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui = hb::ui;

namespace app {
namespace {

constexpr const char* kSettingNames[] = {"亮度", "久坐阈值", "震动强度", "抬腕亮屏"};
constexpr int kLeftX = 48;
constexpr int kControlWidth = 340;
constexpr int kControlHeight = 54;
constexpr int kThemeButtonW = 108;
constexpr int kThemePitch = 120;
constexpr int kThemeCount = static_cast<int>(ui::PaletteId::Count);
static_assert(kLeftX + (kThemeCount - 1) * kThemePitch + kThemeButtonW <=
              ui::kScreenWidth - ui::kSafePx);
static_assert(292 + ui::kButtonHeightPx < 366);
static_assert(366 + 56 <= ui::kContentBottomPx);

}  // namespace

void SettingsScreen::onCreate(lv_obj_t* parent) {
    for (int row = 0; row < kSync; ++row) {
        const int x = kLeftX + (row % 2) * 364;
        const int y = 64 + (row / 2) * 74;
        lv_obj_t* line = ui::makeCard(parent, x, y, kControlWidth, kControlHeight);
        ui::makeLabel(line, kSettingNames[row], ui::bodyFont(), ui::Ink::Text, 13, 16);
        m_value[row] = ui::makeValue(line, ui::bodyFont(), ui::Ink::Sport, 108, 16);
        lv_obj_set_width(m_value[row], 100);
        lv_obj_set_style_text_align(m_value[row], LV_TEXT_ALIGN_RIGHT, 0);
        m_minus[row] = ui::makeGhostButton(line, 224, 2, ui::kTouchTargetPx, ui::kTouchTargetPx,
                                          row == kWrist ? "关" : "-", ui::Ink::CardBorder,
                                          ui::Ink::Text);
        m_plus[row] = ui::makeGhostButton(line, 280, 2, ui::kTouchTargetPx, ui::kTouchTargetPx,
                                         row == kWrist ? "开" : "+", ui::Ink::CardBorder,
                                         ui::Ink::Sport);
        lv_obj_add_event_cb(m_minus[row], &SettingsScreen::onTapped, LV_EVENT_CLICKED, this);
        lv_obj_add_event_cb(m_plus[row], &SettingsScreen::onTapped, LV_EVENT_CLICKED, this);
    }

    ui::makeLabel(parent, "主题配色", ui::bodyFont(), ui::Ink::Text, kLeftX, 220);
    ui::makeLabel(parent, "当前主题", ui::textFont(), ui::Ink::Muted, kLeftX, 253);
    ui::makeLabel(parent, ui::paletteName(ui::currentPaletteId()), ui::textFont(), ui::Ink::Sport,
                  kLeftX + 78, 253);
    for (int i = 0; i < kThemeCount; ++i) {
        const auto id = static_cast<ui::PaletteId>(i);
        const int x = kLeftX + i * kThemePitch;
        const bool selected = id == ui::currentPaletteId();
        m_theme[i] = selected
                         ? ui::makeButton(parent, x, 292, kThemeButtonW, ui::kButtonHeightPx,
                                          ui::paletteName(id), ui::Ink::Sport)
                         : ui::makeGhostButton(parent, x, 292, kThemeButtonW, ui::kButtonHeightPx,
                                               ui::paletteName(id), ui::Ink::CardBorder,
                                               ui::Ink::Text);
        lv_obj_add_event_cb(m_theme[i], &SettingsScreen::onTapped, LV_EVENT_CLICKED, this);
    }

    lv_obj_t* sync = ui::makeCard(parent, kLeftX, 366, 704, 56);
    ui::makeLabel(sync, "立即同步", ui::bodyFont(), ui::Ink::Text, 13, 17);
    m_value[kSync] = ui::makeValue(sync, ui::bodyFont(), ui::Ink::Muted, 435, 17);
    lv_obj_set_width(m_value[kSync], 136);
    lv_obj_set_style_text_align(m_value[kSync], LV_TEXT_ALIGN_RIGHT, 0);
    m_plus[kSync] = ui::makeButton(sync, 589, 3, 102, ui::kTouchTargetPx, "同步", ui::Ink::Sport);
    lv_obj_add_event_cb(m_plus[kSync], &SettingsScreen::onTapped, LV_EVENT_CLICKED, this);
    updateLabels();
}

void SettingsScreen::setCallbacks(const ui::UiCallbacks& callbacks) { m_callbacks = callbacks; }

void SettingsScreen::onEvent(const hb::Event& event) { (void)event; }

void SettingsScreen::onTapped(lv_event_t* event) {
    auto* self = static_cast<SettingsScreen*>(lv_event_get_user_data(event));
    if (self != nullptr) {
        self->handleTap(static_cast<lv_obj_t*>(lv_event_get_target(event)));
    }
}

void SettingsScreen::handleTap(lv_obj_t* target) {
    if (target == nullptr) {
        return;
    }
    for (int i = 0; i < kThemeCount; ++i) {
        if (target == m_theme[i]) {
            const auto id = static_cast<ui::PaletteId>(i);
            if (id != ui::currentPaletteId() && m_callbacks.selectPalette) {
                m_callbacks.selectPalette(id);
            }
            return;
        }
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
            adjust(row, 1);
            return;
        }
    }
}

void SettingsScreen::adjust(int row, int direction) {
    switch (row) {
        case kBrightness:
            m_amount[row] = std::clamp(m_amount[row] + direction * 10, 1, 100);
            if (m_callbacks.setBrightness) {
                m_callbacks.setBrightness(m_amount[row]);
            }
            break;
        case kThreshold:
            m_amount[row] = std::clamp(m_amount[row] + direction * 5, 10, 120);
            if (m_callbacks.setThreshold) {
                m_callbacks.setThreshold(m_amount[row]);
            }
            break;
        case kVibration:
            m_amount[row] = std::clamp(m_amount[row] + direction, 0, 3);
            if (m_callbacks.setVibration) {
                m_callbacks.setVibration(m_amount[row]);
            }
            break;
        case kWrist:
            m_wristOn = direction > 0;
            if (m_callbacks.setWristRaise) {
                m_callbacks.setWristRaise(m_wristOn);
            }
            break;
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
