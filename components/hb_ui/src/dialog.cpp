#include "ui/dialog.h"

#include <cstdio>

#include "ui/fonts.h"
#include "ui/lvgl_compat.h"
#include "ui/theme.h"
#include "ui/widgets.h"

// 弹窗实现：60% 黑遮罩 + 居中卡片 + 主/次两个按钮。
// 久坐与跌倒共用同一份布局，颜色、文案、按钮动作由 DialogSpec 决定。

namespace hb::ui {
namespace {

constexpr int kCardW = 560;
constexpr int kCardH = 300;
constexpr int kDialogRadiusPx = 18;
constexpr int kButtonW = 216;

}  // namespace

lv_obj_t* Dialog::open(lv_obj_t* parent, const DialogSpec& spec) {
    close();
    if (parent == nullptr) {
        return nullptr;
    }
    m_onPrimary = spec.onPrimary;
    m_onSecondary = spec.onSecondary;

    lv_obj_t* root = lv_obj_create(parent);
    if (root == nullptr) {
        return nullptr;
    }
    lv_obj_remove_style(root, nullptr, 0);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_size(root, kScreenWidth, kScreenHeight);
    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(root, 0, 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    m_root = root;

    auto* mask = lv_obj_create(root);
    if (mask == nullptr) {
        close();
        return nullptr;
    }
    lv_obj_remove_style(mask, nullptr, 0);
    lv_obj_set_pos(mask, 0, 0);
    lv_obj_set_size(mask, kScreenWidth, kScreenHeight);
    lv_obj_set_style_bg_color(mask, lv_color_hex(ink(Ink::Mask)), 0);
    lv_obj_set_style_bg_opa(mask, currentPalette().maskOpa, 0);
    lv_obj_remove_flag(mask, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(mask, LV_OBJ_FLAG_CLICKABLE);

    const int cardX = (kScreenWidth - kCardW) / 2;
    const int cardY = (kScreenHeight - kCardH) / 2;
    auto* card = makeCard(root, cardX, cardY, kCardW, kCardH);
    if (card == nullptr) {
        close();
        return nullptr;
    }
    lv_obj_set_style_radius(card, kDialogRadiusPx, 0);
    makeHairline(card, 32, 66, kCardW - 64, spec.accent);
    makeLabel(card, spec.title, titleFont(), Ink::Text, 32, 22);
    auto* description = makeLabel(card, spec.body, bodyFont(), Ink::Text, 32, 87);
    if (description != nullptr) {
        lv_obj_set_width(description, kCardW - 64);
        lv_label_set_long_mode(description, LV_LABEL_LONG_WRAP);
    }
    m_countdown = makeLabel(card, "", bodyFont(), Ink::Muted, 32, 155);

    const int buttonY = kCardH - kButtonHeightPx - 28;
    lv_obj_t* primary =
        makeButton(card, 32, buttonY, kButtonW, kButtonHeightPx, spec.primaryLabel, spec.accent);
    if (primary != nullptr) {
        lv_obj_add_event_cb(primary, &Dialog::onPrimaryClicked, LV_EVENT_CLICKED, this);
    }

    // 次按钮：深色底 + 浅色字，和主按钮形成主次关系。
    lv_obj_t* secondary =
        makeButton(card, kCardW - kButtonW - 32, buttonY, kButtonW, kButtonHeightPx,
                   spec.secondaryLabel, Ink::CardBorder, Ink::Text);
    if (secondary != nullptr) {
        lv_obj_add_event_cb(secondary, &Dialog::onSecondaryClicked, LV_EVENT_CLICKED, this);
    }
    if (compat::animationsEnabled()) {
        lv_anim_t entry;
        lv_anim_init(&entry);
        lv_anim_set_var(&entry, card);
        lv_anim_set_values(&entry, cardY + 10, cardY);
        lv_anim_set_duration(&entry, kDialogAnimMs);
        lv_anim_set_path_cb(&entry, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&entry, [](void* obj, int32_t y) {
            lv_obj_set_y(static_cast<lv_obj_t*>(obj), y);
        });
        lv_anim_start(&entry);
    }
    return m_root;
}

void Dialog::close() {
    if (m_root != nullptr) {
        lv_obj_del(m_root);
        m_root = nullptr;
    }
    m_countdown = nullptr;
    m_onPrimary = nullptr;
    m_onSecondary = nullptr;
}

void Dialog::setCountdown(int seconds) {
    if (m_countdown == nullptr) {
        return;
    }
    char buffer[48];
    const int value = seconds > 0 ? seconds : 0;
    std::snprintf(buffer, sizeof(buffer), "还剩 %d 秒", value);
    lv_label_set_text(m_countdown, buffer);
}

void Dialog::onPrimaryClicked(lv_event_t* event) {
    Dialog* self = static_cast<Dialog*>(lv_event_get_user_data(event));
    if (self == nullptr) {
        return;
    }
    // 先拷贝动作再调用：动作会销毁弹窗（含当前按钮）。
    const std::function<void()> action = self->m_onPrimary;
    if (action) {
        action();
    }
}

void Dialog::onSecondaryClicked(lv_event_t* event) {
    Dialog* self = static_cast<Dialog*>(lv_event_get_user_data(event));
    if (self == nullptr) {
        return;
    }
    const std::function<void()> action = self->m_onSecondary;
    if (action) {
        action();
    }
}

}  // namespace hb::ui
