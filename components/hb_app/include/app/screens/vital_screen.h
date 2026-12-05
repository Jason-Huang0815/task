#pragma once

#include "ui/screen.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

// 心率血氧页：心率与血氧读数、采样状态和 PPG 无数据提示。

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
    lv_obj_t* m_hr = nullptr;
    lv_obj_t* m_spo2 = nullptr;
    lv_obj_t* m_status = nullptr;
};

}  // namespace app
