#include "app/screens/temp_screen.h"

#include <cstdio>

#include "ui/fonts.h"
#include "ui/theme.h"
#include "ui/widgets.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

namespace app {

void TempScreen::onCreate(lv_obj_t* parent) {
    ui::makeLabel(parent, "体温", ui::textFont(), ui::Ink::Muted, 48, 64);
    m_temp = ui::makeValue(parent, ui::clockFont(), ui::Ink::Temp, 40, 78);
    ui::makeLabel(parent, "℃", ui::textFont(), ui::Ink::Muted, 48, 210);

    m_base = ui::makeLabel(parent, "基线 --.-- ℃", ui::bodyFont(), ui::Ink::Muted, 48, 264);
    m_delta = ui::makeValue(parent, ui::bodyFont(), ui::Ink::Temp, 48, 300);

    ui::makeBar(parent, 476, 64, 1, 336, ui::Ink::CardBorder);
    ui::makeLabel(parent, "24 小时", ui::textFont(), ui::Ink::Muted, 508, 72);
    ui::makeHairline(parent, 508, kTrendBaselineY, 268, ui::Ink::CardBorder);
    for (int i = 0; i < kTrendBars; ++i) {
        // 静态趋势形状：日内轻微起伏，未接算法时也有节奏感
        const int h = 24 + ((i * 7) % 5) * 8 + ((i > 12) ? 10 : 0);
        m_bar[i] = ui::makeBar(parent, 508 + i * 11, kTrendBaselineY - h, 6, h, ui::Ink::Temp);
    }
    ui::makeLabel(parent, "00", ui::textFont(), ui::Ink::Muted, 508, 356);
    ui::makeLabel(parent, "06", ui::textFont(), ui::Ink::Muted, 572, 356);
    ui::makeLabel(parent, "12", ui::textFont(), ui::Ink::Muted, 640, 356);
    ui::makeLabel(parent, "18", ui::textFont(), ui::Ink::Muted, 704, 356);
    ui::makeLabel(parent, "24", ui::textFont(), ui::Ink::Muted, 760, 356);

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

void TempScreen::onEvent(const hb::Event& event) { (void)event; }

void TempScreen::refresh(const ui::Model& model) {
    char buffer[32];
    if (m_temp != nullptr) {
        lv_obj_set_style_text_font(m_temp, model.tempValid ? ui::clockFont() : ui::numberFont(), 0);
        lv_obj_set_style_text_color(m_temp,
                                    lv_color_hex(ui::ink(model.tempValid ? ui::Ink::Temp
                                                                        : ui::Ink::Muted)),
                                    0);
    }
    if (ui::fmtTemp(model, buffer, sizeof(buffer))) {
        ui::setText(m_temp, buffer);
    }
    char line[48];
    const int baseAbs =
        model.tempBaselineX100 < 0 ? -model.tempBaselineX100 : model.tempBaselineX100;
    std::snprintf(line, sizeof(line), "基线 %d.%02d ℃", baseAbs / 100, baseAbs % 100);
    ui::setText(m_base, line);

    if (model.tempValid) {
        const int delta = model.tempX100 - model.tempBaselineX100;
        const char sign = delta < 0 ? '-' : '+';
        const int abs = delta < 0 ? -delta : delta;
        std::snprintf(line, sizeof(line), "较基线 %c%d.%02d ℃", sign, abs / 100, abs % 100);
    } else {
        std::snprintf(line, sizeof(line), "较基线 --");
    }
    ui::setText(m_delta, line);
    ui::setVisible(m_badge, !model.tempPageEnabled);
}

}  // namespace app
