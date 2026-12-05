#include "app/screens/vital_screen.h"

#include "ui/fonts.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace ui = hb::ui;

namespace app {

void VitalScreen::onCreate(lv_obj_t* parent) {
    ui::makeLabel(parent, "心率", ui::textFont(), ui::Ink::Muted, 48, 64);
    m_hr = ui::makeValue(parent, ui::clockFont(), ui::Ink::Heart, 40, 84);
    ui::makeLabel(parent, "次/分", ui::textFont(), ui::Ink::Muted, 48, 214);

    lv_obj_t* wave = ui::makeCard(parent, 48, 270, 396, 130);
    ui::makeLabel(wave, "PPG 波形", ui::textFont(), ui::Ink::Text, 16, 12);
    ui::makeLabel(wave, "暂无波形数据", ui::bodyFont(), ui::Ink::Muted, 16, 53);
    ui::makeHairline(wave, 16, 106, 362, ui::Ink::Track);

    ui::makeBar(parent, 476, 64, 1, 336, ui::Ink::CardBorder);
    ui::makeLabel(parent, "血氧 SpO2", ui::textFont(), ui::Ink::Muted, 508, 72);
    m_spo2 = ui::makeValue(parent, ui::numberFont(), ui::Ink::Sport, 508, 96);
    ui::makeLabel(parent, "%", ui::textFont(), ui::Ink::Muted, 508, 156);

    ui::makeHairline(parent, 508, 196, 244, ui::Ink::CardBorder);
    ui::makeLabel(parent, "心率采样", ui::textFont(), ui::Ink::Muted, 508, 228);
    m_status = ui::makeValue(parent, ui::bodyFont(), ui::Ink::Text, 508, 256);
}

void VitalScreen::onEvent(const hb::Event& event) { (void)event; }

void VitalScreen::refresh(const ui::Model& model) {
    char buffer[32];
    const bool heartAvailable = model.hrPageEnabled && model.hrValid;
    const bool oxygenAvailable = model.hrPageEnabled && model.spo2Valid;
    if (m_hr != nullptr) {
        lv_obj_set_style_text_font(m_hr, heartAvailable ? ui::clockFont() : ui::numberFont(), 0);
        lv_obj_set_style_text_color(m_hr,
            lv_color_hex(ui::ink(heartAvailable ? ui::Ink::Heart : ui::Ink::Muted)), 0);
    }
    if (m_spo2 != nullptr) {
        lv_obj_set_style_text_color(m_spo2,
            lv_color_hex(ui::ink(oxygenAvailable ? ui::Ink::Sport : ui::Ink::Muted)), 0);
    }
    if (ui::fmtHr(model, buffer, sizeof(buffer))) {
        ui::setText(m_hr, buffer);
    }
    if (ui::fmtSpo2(model, buffer, sizeof(buffer))) {
        ui::setText(m_spo2, buffer);
    }
    ui::setText(m_status, !model.hrPageEnabled ? "未启用" :
                         (heartAvailable ? "有读数" : "暂无读数"));
}

}  // namespace app
