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
constexpr int kGoalLabelY = 380;
constexpr int kGoalTrackY = 408;

// 原创几何插画：圆眼、微笑、腮红与池塘。不依赖图片解码或额外素材。
void paintFrog(lv_obj_t* parent) {
    constexpr int panelX = 280;
    constexpr int panelY = 246;
    constexpr int panelW = 168;
    constexpr int panelH = 116;
    static_assert(panelX + panelW < kRailX && panelY + panelH < kGoalLabelY);
    lv_obj_t* panel = ui::makeCard(parent, panelX, panelY, panelW, panelH);
    if (panel == nullptr) {
        return;
    }
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0xEEF0CF), 0);
    struct Shape {
        int x, y, w, h;
        uint32_t color;
    };
    constexpr uint32_t leaf = 0x83AC67;
    constexpr uint32_t face = 0xA5C877;
    constexpr uint32_t pupil = 0x253323;
    constexpr uint32_t cream = 0xFFF9E7;
    constexpr uint32_t blush = 0xE79889;
    const Shape shapes[] = {
        {12, 91, 142, 15, 0xD3E5B3}, {29, 96, 108, 4, 0xBCD5A0}, // 池塘倒影
        {55, 69, 56, 31, leaf}, {37, 82, 30, 15, leaf}, {99, 82, 30, 15, leaf}, // 身体和脚
        {45, 21, 33, 34, face}, {88, 21, 33, 34, face}, {35, 35, 96, 48, face}, // 头和眼突
        {51, 26, 24, 24, cream}, {91, 26, 24, 24, cream},
        {59, 32, 11, 13, pupil}, {95, 32, 11, 13, pupil},
        {61, 33, 4, 4, cream}, {97, 33, 4, 4, cream},
        {47, 54, 15, 8, blush}, {104, 54, 15, 8, blush},
        {73, 52, 20, 10, pupil}, {70, 48, 26, 8, face}, // 嘴角向上的弧
        {20, 43, 8, 8, 0xD9AD55}, {137, 25, 6, 6, 0xD9AD55},
    };
    for (const Shape& s : shapes) {
        lv_obj_t* shape = ui::makeBar(panel, s.x, s.y, s.w, s.h, ui::Ink::Sport);
        if (shape != nullptr) {
            lv_obj_set_style_bg_color(shape, lv_color_hex(s.color), 0);
            lv_obj_clear_flag(shape, LV_OBJ_FLAG_CLICKABLE);
        }
    }
}

int percentOf(uint32_t value, uint32_t total) {
    if (total == 0) {
        return 0;
    }
    int percent = static_cast<int>(value * 100 / total);
    return percent > 100 ? 100 : percent;
}

}  // namespace

void WatchFace::onCreate(lv_obj_t* parent) {
    // 换主题会重建页面并再次调用 onCreate；旧缓存不能沿用到新控件上。
    m_hasRendered = false;
    ui::makeLabel(parent, "现在", ui::textFont(), ui::Ink::Muted, 48, 58);
    m_time = ui::makeValue(parent, ui::clockFont(), ui::Ink::Text, 40, 90);
    ui::makeHairline(parent, 48, 232, 360, ui::Ink::CardBorder);
    m_date = ui::makeValue(parent, ui::bodyFont(), ui::Ink::Text, 48, 248);
    m_weekday = ui::makeValue(parent, ui::textFont(), ui::Ink::Muted, 48, 280);

    if (ui::currentPaletteId() == ui::PaletteId::Naiwa) {
        paintFrog(parent);
    }
    m_goalText = ui::makeValue(parent, ui::textFont(), ui::Ink::Muted, 48, kGoalLabelY);
    ui::makeBar(parent, 48, kGoalTrackY, kGoalTrackW, 4, ui::Ink::CardBorder);
    m_goalFill = ui::makeBar(parent, 48, kGoalTrackY, 0, 4, ui::Ink::Sport);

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
    if (!m_hasRendered || model.epochSec != m_lastEpoch) {
        if (ui::fmtClock(model.epochSec, buffer, sizeof(buffer))) {
            ui::setText(m_time, buffer);
        }
        if (ui::fmtDate(model.epochSec, buffer, sizeof(buffer))) {
            ui::setText(m_date, buffer);
        }
        if (ui::fmtWeekday(model.epochSec, buffer, sizeof(buffer))) {
            ui::setText(m_weekday, buffer);
        }
        m_lastEpoch = model.epochSec;
    }

    if (!m_hasRendered || model.steps != m_lastSteps) {
        if (ui::fmtSteps(model.steps, buffer, sizeof(buffer))) {
            ui::setText(m_steps, buffer);
        }
        const int percent = percentOf(model.steps, 8000);
        char goal[48];
        std::snprintf(goal, sizeof(goal), "今日目标 8 000 步 · 已完成 %d%%", percent);
        ui::setText(m_goalText, goal);
        if (m_goalFill != nullptr) {
            const int width = (kGoalTrackW * percent) / 100;
            ui::setVisible(m_goalFill, width > 0);
            lv_obj_set_width(m_goalFill, width);
        }
        m_lastSteps = model.steps;
    }

    // 数值无效时只显示占位符，原始传感器数值变化不应引发重绘。
    const bool hrShown = model.hrPageEnabled && model.hrValid;
    const uint8_t hr = hrShown ? model.hr : 0;
    if (!m_hasRendered || hrShown != m_lastHrShown || (hrShown && hr != m_lastHr)) {
        if (ui::fmtHr(model, buffer, sizeof(buffer))) {
            ui::setText(m_hr, buffer);
        }
        m_lastHrShown = hrShown;
        m_lastHr = hr;
    }

    const bool tempShown = model.tempPageEnabled && model.tempValid;
    const int16_t temp = tempShown ? model.tempX100 : 0;
    if (!m_hasRendered || tempShown != m_lastTempShown || (tempShown && temp != m_lastTemp)) {
        if (ui::fmtTemp(model, buffer, sizeof(buffer))) {
            ui::setText(m_temp, buffer);
        }
        m_lastTempShown = tempShown;
        m_lastTemp = temp;
    }

    m_hasRendered = true;
}

}  // namespace app
