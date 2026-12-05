#include "app/screens/sedentary_screen.h"

#include <cstdio>

#include "ui/fonts.h"
#include "ui/theme.h"
#include "ui/widgets.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

// 久坐页实现：左侧数据卡（分钟数 / 状态 / 两个按钮），右侧倒计时环。

namespace app {
namespace {

constexpr int kSnoozeMinutes = 10;

int percentOf(int value, int total) {
    if (total <= 0) {
        return 0;
    }
    int percent = value * 100 / total;
    if (percent < 0) {
        percent = 0;
    }
    if (percent > 100) {
        percent = 100;
    }
    return percent;
}

}  // namespace

void SedentaryScreen::onCreate(lv_obj_t* parent) {
    // 左侧：240 px 环 + 环内已坐分钟数；右侧：状态、说明、两个动作按钮。
    ui::makeLabel(parent, "已坐时长", ui::textFont(), ui::Ink::Muted, 56, 72);
    m_arc = ui::makeArc(parent, 56, 96, 240, 14, ui::Ink::Sport, ui::Ink::CardBorder);
    m_minutes = ui::makeValue(parent, ui::numberFont(), ui::Ink::Sport, 96, 186);
    if (m_minutes != nullptr) {
        lv_obj_set_width(m_minutes, 160);
        lv_obj_set_style_text_align(m_minutes, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_t* unit = ui::makeLabel(parent, "分钟", ui::textFont(), ui::Ink::Muted, 96, 240);
    if (unit != nullptr) {
        lv_obj_set_width(unit, 160);
        lv_obj_set_style_text_align(unit, LV_TEXT_ALIGN_CENTER, 0);
    }
    m_arcValue = ui::makeValue(parent, ui::textFont(), ui::Ink::Muted, 96, 268);
    if (m_arcValue != nullptr) {
        lv_obj_set_width(m_arcValue, 160);
        lv_obj_set_style_text_align(m_arcValue, LV_TEXT_ALIGN_CENTER, 0);
    }

    ui::makeBar(parent, 352, 64, 1, 336, ui::Ink::CardBorder);

    m_status = ui::makeValue(parent, ui::titleFont(), ui::Ink::Text, 388, 96);
    m_hint = ui::makeLabel(parent, "", ui::bodyFont(), ui::Ink::Muted, 388, 146);
    if (m_hint != nullptr) {
        lv_obj_set_width(m_hint, 380);
        lv_label_set_long_mode(m_hint, LV_LABEL_LONG_WRAP);
    }

    m_standUp =
        ui::makeButton(parent, 388, 236, 196, ui::kButtonHeightPx, "我起来了", ui::Ink::Sport);
    if (m_standUp != nullptr) {
        lv_obj_add_event_cb(m_standUp, &SedentaryScreen::onStandUpClicked, LV_EVENT_CLICKED, this);
    }
    m_snooze = ui::makeButton(parent, 600, 236, 176, ui::kButtonHeightPx, "稍后 10 分钟",
                              ui::Ink::CardBorder, ui::Ink::Text);
    if (m_snooze != nullptr) {
        lv_obj_add_event_cb(m_snooze, &SedentaryScreen::onSnoozeClicked, LV_EVENT_CLICKED, this);
    }
    ui::makeLabel(parent, "免打扰 22:00 – 07:00", ui::textFont(), ui::Ink::Muted, 388, 320);
}

void SedentaryScreen::setCallbacks(const ui::UiCallbacks& callbacks) { m_callbacks = callbacks; }

void SedentaryScreen::onEvent(const hb::Event& event) { (void)event; }

void SedentaryScreen::onStandUpClicked(lv_event_t* event) {
    SedentaryScreen* self = static_cast<SedentaryScreen*>(lv_event_get_user_data(event));
    if (self != nullptr && self->m_callbacks.standUp) {
        self->m_callbacks.standUp();
    }
}

void SedentaryScreen::onSnoozeClicked(lv_event_t* event) {
    SedentaryScreen* self = static_cast<SedentaryScreen*>(lv_event_get_user_data(event));
    if (self != nullptr && self->m_callbacks.snooze) {
        self->m_callbacks.snooze();
    }
}

void SedentaryScreen::refresh(const ui::Model& model) {
    char buffer[32];
    char line[48];

    if (ui::fmtSitting(model.sittingMin, buffer, sizeof(buffer))) {
        ui::setText(m_minutes, buffer);
    }
    ui::setText(m_status, ui::sitPhaseText(model.sit));

    int percent = 0;
    ui::Ink arcColor = ui::Ink::Sport;
    switch (model.sit) {
        case ui::SitPhase::Alerting:
            percent = 100;
            arcColor = ui::Ink::Heart;
            std::snprintf(line, sizeof(line), "该起来活动一下");
            break;
        case ui::SitPhase::Snoozed:
            percent = percentOf(model.snoozeLeftMin, kSnoozeMinutes);
            arcColor = ui::Ink::Temp;
            std::snprintf(line, sizeof(line), "%u 分钟后重新提醒",
                          static_cast<unsigned>(model.snoozeLeftMin));
            break;
        default:
            percent = percentOf(model.sittingMin, model.thresholdMin);
            std::snprintf(line, sizeof(line), "每 %u 分钟提醒一次",
                          static_cast<unsigned>(model.thresholdMin));
            break;
    }
    ui::setText(m_hint, line);
    ui::setArcPercent(m_arc, percent);
    if (m_arc != nullptr) {
        lv_obj_set_style_arc_color(m_arc, lv_color_hex(ui::ink(arcColor)), LV_PART_INDICATOR);
    }
    std::snprintf(line, sizeof(line), "%d%%", percent);
    ui::setText(m_arcValue, line);
}

}  // namespace app
