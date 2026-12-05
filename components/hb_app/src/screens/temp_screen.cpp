#include "app/screens/temp_screen.h"

#include <cstdio>

#include "ui/fonts.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui = hb::ui;

namespace app {

void TempScreen::onCreate(lv_obj_t* parent) {
    ui::makeLabel(parent, "体温", ui::textFont(), ui::Ink::Muted, 48, 64);
    m_temp = ui::makeValue(parent, ui::clockFont(), ui::Ink::Temp, 40, 84);
    ui::makeLabel(parent, "℃", ui::textFont(), ui::Ink::Muted, 48, 214);
    m_base = ui::makeValue(parent, ui::bodyFont(), ui::Ink::Muted, 48, 278);
    m_delta = ui::makeValue(parent, ui::bodyFont(), ui::Ink::Temp, 48, 314);

    ui::makeBar(parent, 476, 64, 1, 336, ui::Ink::CardBorder);
    ui::makeLabel(parent, "体温采样", ui::textFont(), ui::Ink::Muted, 508, 72);
    m_status = ui::makeValue(parent, ui::bodyFont(), ui::Ink::Text, 508, 99);

    lv_obj_t* trend = ui::makeCard(parent, 508, 166, 244, 234);
    ui::makeLabel(trend, "24 小时趋势", ui::textFont(), ui::Ink::Text, 16, 14);
    ui::makeLabel(trend, "暂无历史数据", ui::bodyFont(), ui::Ink::Muted, 16, 90);
    ui::makeHairline(trend, 16, 173, 210, ui::Ink::Track);
    ui::makeLabel(trend, "00:00", ui::textFont(), ui::Ink::Muted, 16, 184);
    ui::makeLabel(trend, "12:00", ui::textFont(), ui::Ink::Muted, 101, 184);
    ui::makeLabel(trend, "24:00", ui::textFont(), ui::Ink::Muted, 183, 184);
}

void TempScreen::onEvent(const hb::Event& event) { (void)event; }

void TempScreen::refresh(const ui::Model& model) {
    char buffer[32];
    const bool available = model.tempPageEnabled && model.tempValid;
    if (m_temp != nullptr) {
        lv_obj_set_style_text_font(m_temp, available ? ui::clockFont() : ui::numberFont(), 0);
        lv_obj_set_style_text_color(m_temp,
            lv_color_hex(ui::ink(available ? ui::Ink::Temp : ui::Ink::Muted)), 0);
    }
    if (ui::fmtTemp(model, buffer, sizeof(buffer))) {
        ui::setText(m_temp, buffer);
    }
    char line[48];
    const int base = model.tempBaselineX100;
    const int baseAbs = base < 0 ? -base : base;
    std::snprintf(line, sizeof(line), "基线 %s%d.%02d ℃", base < 0 ? "-" : "",
                  baseAbs / 100, baseAbs % 100);
    ui::setText(m_base, line);

    if (available) {
        const int delta = model.tempX100 - base;
        const int magnitude = delta < 0 ? -delta : delta;
        std::snprintf(line, sizeof(line), "较基线 %s%d.%02d ℃",
                      delta < 0 ? "-" : (delta > 0 ? "+" : ""),
                      magnitude / 100, magnitude % 100);
    } else {
        std::snprintf(line, sizeof(line), "较基线 --");
    }
    ui::setText(m_delta, line);
    ui::setText(m_status, !model.tempPageEnabled ? "未启用" :
                         (available ? "有读数" : "暂无读数"));
}

}  // namespace app
