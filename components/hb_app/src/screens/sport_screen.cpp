#include "app/screens/sport_screen.h"

#include <cstdio>

#include "ui/fonts.h"
#include "ui/theme.h"
#include "ui/widgets.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

// 运动页实现：左栏 = 步数主角 + 目标进度；右栏 = 三项指标 + 7 天柱状图。

namespace app {
namespace {

constexpr int kGoalSteps = 8000;
constexpr int kBarW = 22;
constexpr int kBarPitch = 46;
constexpr int kGoalTrackW = 340;

int percentOf(uint32_t value, uint32_t total) {
    if (total == 0) {
        return 0;
    }
    int p = static_cast<int>(value * 100 / total);
    return p > 100 ? 100 : p;
}

}  // namespace

void SportScreen::onCreate(lv_obj_t* parent) {
    ui::makeLabel(parent, "今日步数", ui::textFont(), ui::Ink::Muted, 48, 72);
    m_steps = ui::makeValue(parent, ui::clockFont(), ui::Ink::Sport, 40, 86);
    ui::makeLabel(parent, "步", ui::textFont(), ui::Ink::Muted, 136, 172);

    ui::makeBar(parent, 48, 250, kGoalTrackW, 4, ui::Ink::CardBorder);
    m_goalFill = ui::makeBar(parent, 48, 250, 6, 4, ui::Ink::Sport);
    m_goalText = ui::makeValue(parent, ui::textFont(), ui::Ink::Muted, 48, 268);

    ui::makeBar(parent, 436, 72, 1, 340, ui::Ink::CardBorder);

    struct Row {
        const char* label;
        const char* unit;
        int y;
    };
    const Row rows[3] = {{"距离", "km", 84}, {"热量", "kcal", 180}, {"活跃", "分钟", 276}};
    lv_obj_t** values[3] = {&m_distance, &m_kcal, &m_active};
    for (int i = 0; i < 3; ++i) {
        ui::makeLabel(parent, rows[i].label, ui::textFont(), ui::Ink::Muted, 468, rows[i].y);
        *values[i] = ui::makeValue(parent, ui::numberFont(), ui::Ink::Text, 468, rows[i].y + 22);
        lv_obj_t* unit = ui::makeLabel(parent, rows[i].unit, ui::textFont(), ui::Ink::Muted,
                                       596, rows[i].y + 34);
        if (unit != nullptr) {
            lv_obj_set_width(unit, 120);
            lv_obj_set_style_text_align(unit, LV_TEXT_ALIGN_RIGHT, 0);
        }
        if (i < 2) {
            ui::makeHairline(parent, 468, rows[i].y + 78, 308, ui::Ink::CardBorder);
        }
    }

    ui::makeHairline(parent, 468, 350, 308, ui::Ink::CardBorder);
    ui::makeLabel(parent, "最近 7 天", ui::textFont(), ui::Ink::Muted, 468, 362);
    ui::makeHairline(parent, 468, kBarBaselineY, 308, ui::Ink::CardBorder);
    for (int i = 0; i < kDayCount; ++i) {
        m_day[i] = ui::makeBar(parent, 472 + i * kBarPitch, kBarBaselineY - 4, kBarW, 4,
                               ui::Ink::Sport);
    }
}

void SportScreen::onEvent(const hb::Event& event) { (void)event; }

void SportScreen::layoutBars(const ui::Model& model) {
    uint16_t peak = 1;
    for (int i = 0; i < kDayCount; ++i) {
        if (model.sevenDay[i] > peak) {
            peak = model.sevenDay[i];
        }
    }
    for (int i = 0; i < kDayCount; ++i) {
        if (m_day[i] == nullptr) {
            continue;
        }
        int h = static_cast<int>((static_cast<int>(model.sevenDay[i]) * kBarMaxH) / peak);
        if (h < 4) {
            h = 4;
        }
        lv_obj_set_height(m_day[i], h);
        lv_obj_set_y(m_day[i], kBarBaselineY - h);
    }
}

void SportScreen::refresh(const ui::Model& model) {
    char buffer[48];
    if (ui::fmtSteps(model.steps, buffer, sizeof(buffer))) {
        ui::setText(m_steps, buffer);
    }
    const int percent = percentOf(model.steps, kGoalSteps);
    char line[48];
    std::snprintf(line, sizeof(line), "目标 8 000 步 · 已完成 %d%%", percent);
    ui::setText(m_goalText, line);
    if (m_goalFill != nullptr) {
        int width = (kGoalTrackW * percent) / 100;
        if (width < 6) {
            width = 6;
        }
        lv_obj_set_width(m_goalFill, width);
    }

    std::snprintf(line, sizeof(line), "%.1f", static_cast<double>(model.distanceM) / 1000.0);
    ui::setText(m_distance, line);
    std::snprintf(line, sizeof(line), "%u", static_cast<unsigned>(model.kcal));
    ui::setText(m_kcal, line);
    std::snprintf(line, sizeof(line), "%u", static_cast<unsigned>(model.activeMin));
    ui::setText(m_active, line);
    layoutBars(model);
}

}  // namespace app
