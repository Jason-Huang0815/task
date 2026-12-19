#pragma once

#include "ui/screen.h"

// hb_ui 的公共类型在 hb::ui 里；应用层用短别名，写页面代码更省字符。
namespace ui = hb::ui;

// 表盘页：左侧"现在"大字（112 px）+ 日期 + 今日目标进度条；
// 右侧一列三项指标（步数 / 心率 / 体温），用 1 px 细线分隔，不铺卡片底色。
// 构图借自高级腕表：单一视觉主角（时间）、细线分层、极简标签。

namespace app {

class WatchFace : public ui::Screen {
public:
    ui::PageId id() const override { return ui::PageId::Watch; }
    const char* title() const override { return "表盘"; }

    void onCreate(lv_obj_t* parent) override;
    void onEnter() override {}
    void onLeave() override {}
    void onEvent(const hb::Event& event) override;
    void refresh(const ui::Model& model) override;

private:
    lv_obj_t* m_time = nullptr;
    lv_obj_t* m_date = nullptr;
    lv_obj_t* m_weekday = nullptr;
    lv_obj_t* m_goalText = nullptr;
    lv_obj_t* m_goalFill = nullptr;
    lv_obj_t* m_steps = nullptr;
    lv_obj_t* m_hr = nullptr;
    lv_obj_t* m_temp = nullptr;

    // 上一次真正渲染的原始值；只有原始值变了才重新格式化并写控件。
    // 每秒 tick 时大部分字段不变，setText 的判等则作为第二道防线。
    bool m_hasRendered = false;
    uint32_t m_lastEpoch = 0;
    uint16_t m_lastSteps = 0;
    bool m_lastHrShown = false;
    uint8_t m_lastHr = 0;
    bool m_lastTempShown = false;
    int16_t m_lastTemp = 0;
};

}  // namespace app
