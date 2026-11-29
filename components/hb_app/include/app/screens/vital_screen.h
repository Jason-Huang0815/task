#pragma once

#include "ui/screen.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

// 心率血氧页：左侧 112 px 心率大数字 + PPG 细柱波形；右侧 SpO2 / 信号质量，
// 未接入算法时右上角挂一枚"未启用"细线徽标（不是空白）。

namespace app {

class VitalScreen : public ui::Screen {
public:
    ui::PageId id() const override { return ui::PageId::Heart; }
    const char* title() const override { return "心率血氧"; }

    void onCreate(lv_obj_t* parent) override;
    void onEnter() override {}
    void onLeave() override {}
    void onEvent(const hb::Event& event) override;
    void refresh(const ui::Model& model) override;

private:
    static constexpr int kWaveBars = 40;

    lv_obj_t* m_hr = nullptr;
    lv_obj_t* m_unit = nullptr;
    lv_obj_t* m_spo2 = nullptr;
    lv_obj_t* m_badge = nullptr;
    lv_obj_t* m_signal[4] = {nullptr};
    lv_obj_t* m_wave[kWaveBars] = {nullptr};
};

}  // namespace app
