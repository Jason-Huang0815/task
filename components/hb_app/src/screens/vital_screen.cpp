#include "app/screens/vital_screen.h"

#include "ui/fonts.h"
#include "ui/theme.h"
#include "ui/widgets.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

namespace app {
namespace {

// 固定的 PPG 形状：不接算法时也给出可读的"波形感"，不是随机噪声。
constexpr int kWaveShape[40] = {8,  10, 12, 14, 22, 34, 26, 16, 12, 10, 9,  8,  10, 12,
                                16, 26, 38, 28, 18, 12, 10, 9,  8,  9,  11, 13, 20, 30,
                                22, 14, 11, 9,  8,  8,  9,  10, 12, 14, 18, 12};

int percentOf(int value, int total) {
    if (total <= 0) {
        return 0;
    }
    int p = value * 100 / total;
    return p > 100 ? 100 : p;
}

}  // namespace

void VitalScreen::onCreate(lv_obj_t* parent) {
    ui::makeLabel(parent, "心率", ui::textFont(), ui::Ink::Muted, 48, 64);
    m_hr = ui::makeValue(parent, ui::clockFont(), ui::Ink::Heart, 40, 78);
    m_unit = ui::makeLabel(parent, "次/分", ui::textFont(), ui::Ink::Muted, 48, 140);

    ui::makeLabel(parent, "PPG 波形", ui::textFont(), ui::Ink::Muted, 48, 288);
    for (int i = 0; i < kWaveBars; ++i) {
        const int h = kWaveShape[i];
        m_wave[i] = ui::makeBar(parent, 48 + i * 10, 388 - h, 4, h, ui::Ink::Heart);
    }
    ui::makeHairline(parent, 48, 390, 396, ui::Ink::CardBorder);

    ui::makeBar(parent, 476, 64, 1, 336, ui::Ink::CardBorder);

    ui::makeLabel(parent, "血氧 SpO2", ui::textFont(), ui::Ink::Muted, 508, 72);
    m_spo2 = ui::makeValue(parent, ui::numberFont(), ui::Ink::Sport, 508, 96);
    ui::makeLabel(parent, "%", ui::textFont(), ui::Ink::Muted, 566, 106);

    ui::makeLabel(parent, "信号质量", ui::textFont(), ui::Ink::Muted, 508, 196);
    for (int i = 0; i < 4; ++i) {
        const int h = 10 + i * 6;
        m_signal[i] = ui::makeBar(parent, 508 + i * 18, 260 - h, 10, h, ui::Ink::CardBorder);
    }

    m_badge = lv_obj_create(parent);
    if (m_badge != nullptr) {
        lv_obj_remove_style(m_badge, nullptr, 0);
        lv_obj_set_pos(m_badge, 648, 64);
        lv_obj_set_size(m_badge, 104, 30);
        lv_obj_set_style_radius(m_badge, 15, 0);
        lv_obj_set_style_border_width(m_badge, 1, 0);
        lv_obj_set_style_border_color(m_badge, lv_color_hex(ui::ink(ui::Ink::CardBorder)), 0);
        lv_obj_set_style_bg_opa(m_badge, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(m_badge, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t* text = ui::makeLabel(m_badge, "未启用", ui::textFont(), ui::Ink::Muted, 0, 0);
        if (text != nullptr) {
            lv_obj_align(text, LV_ALIGN_CENTER, 0, 0);
        }
    }
}

void VitalScreen::onEvent(const hb::Event& event) { (void)event; }

void VitalScreen::refresh(const ui::Model& model) {
    char buffer[32];
    // 没有有效读数时退回 48 px 的 "--"，112 px 的破折号会像两根色块。
    if (m_hr != nullptr) {
        lv_obj_set_style_text_font(m_hr, model.hrValid ? ui::clockFont() : ui::numberFont(), 0);
        lv_obj_set_style_text_color(m_hr,
                                    lv_color_hex(ui::ink(model.hrValid ? ui::Ink::Heart
                                                                     : ui::Ink::Muted)),
                                    0);
    }
    if (m_unit != nullptr) {
        lv_obj_set_y(m_unit, model.hrValid ? 206 : 140);
    }
    if (m_spo2 != nullptr) {
        lv_obj_set_style_text_color(m_spo2,
                                    lv_color_hex(ui::ink(model.spo2Valid ? ui::Ink::Sport
                                                                        : ui::Ink::Muted)),
                                    0);
    }
    if (ui::fmtHr(model, buffer, sizeof(buffer))) {
        ui::setText(m_hr, buffer);
    }
    if (ui::fmtSpo2(model, buffer, sizeof(buffer))) {
        ui::setText(m_spo2, buffer);
    }
    ui::setVisible(m_badge, !model.hrPageEnabled);
    const int quality = model.hrValid ? percentOf(model.hr, 160) : 0;
    const int lit = quality / 25;
    for (int i = 0; i < 4; ++i) {
        ui::setColor(m_signal[i], i < lit ? ui::Ink::Sport : ui::Ink::CardBorder);
    }
}

}  // namespace app
