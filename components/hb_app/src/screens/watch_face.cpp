#include "app/screens/watch_face.h"

#include <cstdio>

#include "ui/fonts.h"
#include "ui/theme.h"
#include "ui/widgets.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

// 表盘页实现。网格：左栏 24–464，竖细线 488，右栏 520–776。
// 字号阶梯：时间 112 / 指标数值 48 / 日期 20 / 标签 16。

namespace app {
namespace {

constexpr int kRailX = 488;
constexpr int kRightX = 520;
constexpr int kRightW = 256;
constexpr int kGoalTrackW = 320;

int percentOf(uint32_t value, uint32_t total) {
    if (total == 0) {
        return 0;
    }
    int percent = static_cast<int>(value * 100 / total);
    return percent > 100 ? 100 : percent;
}

}  // namespace

void WatchFace::onCreate(lv_obj_t* parent) {
    ui::makeLabel(parent, "现在", ui::textFont(), ui::Ink::Muted, 48, 58);
    m_time = ui::makeValue(parent, ui::clockFont(), ui::Ink::Text, 40, 90);
    ui::makeHairline(parent, 48, 232, 360, ui::Ink::CardBorder);
    m_date = ui::makeValue(parent, ui::bodyFont(), ui::Ink::Text, 48, 248);
    m_weekday = ui::makeValue(parent, ui::textFont(), ui::Ink::Muted, 48, 280);

    m_goalText = ui::makeValue(parent, ui::textFont(), ui::Ink::Muted, 48, 344);
    ui::makeBar(parent, 48, 372, kGoalTrackW, 4, ui::Ink::CardBorder);
    m_goalFill = ui::makeBar(parent, 48, 372, 0, 4, ui::Ink::Sport);

    ui::makeBar(parent, kRailX, 64, 1, 360, ui::Ink::CardBorder);

    struct Row {
        const char* label;
        ui::Ink color;
        int y;
    };
    const Row rows[3] = {{"步数", ui::Ink::Sport, 64},
                         {"心率", ui::Ink::Heart, 184},
                         {"体温", ui::Ink::Temp, 304}};
    lv_obj_t** values[3] = {&m_steps, &m_hr, &m_temp};
    const char* units[3] = {"步", "次/分", "℃"};
    for (int i = 0; i < 3; ++i) {
        ui::makeLabel(parent, rows[i].label, ui::textFont(), ui::Ink::Muted, kRightX, rows[i].y);
        *values[i] = ui::makeValue(parent, ui::numberFont(), rows[i].color, kRightX,
                                   rows[i].y + 26);
        lv_obj_t* unit = ui::makeLabel(parent, units[i], ui::textFont(), ui::Ink::Muted,
                                       kRightX + kRightW - 56, rows[i].y + 56);
        if (unit != nullptr) {
            lv_obj_set_width(unit, 56);
            lv_obj_set_style_text_align(unit, LV_TEXT_ALIGN_RIGHT, 0);
        }
        if (i < 2) {
            ui::makeHairline(parent, kRightX, rows[i].y + 104, kRightW, ui::Ink::CardBorder);
        }
    }
}

void WatchFace::onEvent(const hb::Event& event) { (void)event; }

void WatchFace::refresh(const ui::Model& model) {
    char buffer[48];
    if (ui::fmtClock(model.epochSec, buffer, sizeof(buffer))) {
        ui::setText(m_time, buffer);
    }
    if (ui::fmtDate(model.epochSec, buffer, sizeof(buffer))) {
        ui::setText(m_date, buffer);
    }
    if (ui::fmtWeekday(model.epochSec, buffer, sizeof(buffer))) {
        ui::setText(m_weekday, buffer);
    }
    if (ui::fmtSteps(model.steps, buffer, sizeof(buffer))) {
        ui::setText(m_steps, buffer);
    }
    if (ui::fmtHr(model, buffer, sizeof(buffer))) {
        ui::setText(m_hr, buffer);
    }
    if (ui::fmtTemp(model, buffer, sizeof(buffer))) {
        ui::setText(m_temp, buffer);
    }

    const int percent = percentOf(model.steps, 8000);
    char goal[48];
    std::snprintf(goal, sizeof(goal), "今日目标 8 000 步 · 已完成 %d%%", percent);
    ui::setText(m_goalText, goal);
    if (m_goalFill != nullptr) {
        const int width = (kGoalTrackW * percent) / 100;
        lv_obj_set_width(m_goalFill, width < 6 ? 6 : width);
    }
}

}  // namespace app
