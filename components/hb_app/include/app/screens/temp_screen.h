#pragma once

#include "ui/screen.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

// 体温页：当前温度与基线偏差、采样状态及 24 小时历史区。

namespace app {

class TempScreen : public ui::Screen {
public:
    ui::PageId id() const override { return ui::PageId::Temp; }
    const char* title() const override { return "体温"; }

    void onCreate(lv_obj_t* parent) override;
    void onEnter() override {}
    void onLeave() override {}
    void onEvent(const hb::Event& event) override;
    void refresh(const ui::Model& model) override;

private:
    lv_obj_t* m_temp = nullptr;
    lv_obj_t* m_base = nullptr;
    lv_obj_t* m_delta = nullptr;
    lv_obj_t* m_status = nullptr;
};

}  // namespace app
