#pragma once

#include "ui/screen.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

// 运动页：左侧"今日步数"112 px 大字 + 目标进度条，右侧三行指标 + 最近 7 天柱状图。

namespace app {

class SportScreen : public ui::Screen {
public:
    ui::PageId id() const override { return ui::PageId::Sport; }
    const char* title() const override { return "运动"; }

    void onCreate(lv_obj_t* parent) override;
    void onEnter() override {}
    void onLeave() override {}
    void onEvent(const hb::Event& event) override;
    void refresh(const ui::Model& model) override;

private:
    static constexpr int kDayCount = 7;
    static constexpr int kBarMaxH = 84;
    static constexpr int kBarBaselineY = 412;

    void layoutBars(const ui::Model& model);

    lv_obj_t* m_steps = nullptr;
    lv_obj_t* m_goalText = nullptr;
    lv_obj_t* m_goalFill = nullptr;
    lv_obj_t* m_distance = nullptr;
    lv_obj_t* m_kcal = nullptr;
    lv_obj_t* m_active = nullptr;
    lv_obj_t* m_day[kDayCount] = {nullptr};
};

}  // namespace app
