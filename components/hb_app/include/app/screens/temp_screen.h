#pragma once

#include "ui/screen.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

// 体温页：左侧 112 px 当前温度 + 基线偏差；右侧 24 小时细柱趋势。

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
    static constexpr int kTrendBars = 24;
    static constexpr int kTrendBaselineY = 348;

    lv_obj_t* m_temp = nullptr;
    lv_obj_t* m_base = nullptr;
    lv_obj_t* m_delta = nullptr;
    lv_obj_t* m_badge = nullptr;
    lv_obj_t* m_bar[kTrendBars] = {nullptr};
};

}  // namespace app
