#include "ui/palette.h"

// 调色板表：每套都保证「主文字 vs 背景」「强调色 vs 卡片」对比度 >= 4.5:1，
// 数值由 tools/check_palette_contrast.py 校验（见仓库 tools/）。

namespace hb::ui {
namespace {

constexpr Palette kPalettes[] = {
    // 深夜青（默认）：深蓝底 + 青绿强调，原设计稿
    {"深夜青", true, 0x0B1220, 0x152238, 0x243350, 0xF8FAFC, 0x94A3B8,
     0x2DD4BF, 0xFF5A6E, 0xFBBF24, 0x0B1220, 0x243350, 153},
    // 莫兰迪暮色：低饱和灰粉，安静不刺眼
    {"莫兰迪", true, 0x1C1A1F, 0x272429, 0x3A353D, 0xF2ECEF, 0xA99FA6,
     0xC89FA6, 0xD97B85, 0xD9B382, 0x1C1A1F, 0x3A353D, 153},
    // 赛博紫：深紫底 + 霓虹紫，夜跑/运动感
    {"赛博紫", true, 0x0A0616, 0x171030, 0x2A1F55, 0xEFE9FF, 0x9A8FC4,
     0x9D7BFF, 0xFF4D8D, 0xFFC857, 0x0A0616, 0x2A1F55, 153},
    // 森林墨：墨绿底 + 薄荷绿，护眼
    {"森林墨", true, 0x08150F, 0x10231A, 0x1E3A2B, 0xE8F5EC, 0x8FB3A0,
     0x34D399, 0xF87171, 0xE9C46A, 0x08150F, 0x1E3A2B, 153},
    // 暖沙浅色：米底白卡，白天户外看得清（浅色主题，遮罩轻一些）
    {"暖沙", false, 0xF5EFE6, 0xFFFFFF, 0xE2D6C5, 0x2B2419, 0x7A6A57,
     0xA85A2A, 0xC0303F, 0x9A6B00, 0xFFFFFF, 0xE2D6C5, 120},
};

PaletteId g_current = PaletteId::Midnight;

}  // namespace

const Palette& palette(PaletteId id) {
    const auto index = static_cast<int>(id);
    if (index < 0 || index >= static_cast<int>(PaletteId::Count)) {
        return kPalettes[0];
    }
    return kPalettes[index];
}

const Palette& currentPalette() { return palette(g_current); }

PaletteId currentPaletteId() { return g_current; }

void setPalette(PaletteId id) {
    const auto index = static_cast<int>(id);
    if (index >= 0 && index < static_cast<int>(PaletteId::Count)) {
        g_current = id;
    }
}

PaletteId nextPalette(PaletteId id) {
    const auto index = (static_cast<int>(id) + 1) % static_cast<int>(PaletteId::Count);
    return static_cast<PaletteId>(index);
}

const char* paletteName(PaletteId id) { return palette(id).name; }

uint32_t ink(Ink token) {
    const Palette& p = currentPalette();
    switch (token) {
        case Ink::Bg:
            return p.bg;
        case Ink::Card:
            return p.card;
        case Ink::CardBorder:
            return p.cardBorder;
        case Ink::Text:
            return p.text;
        case Ink::Muted:
            return p.muted;
        case Ink::Sport:
            return p.sport;
        case Ink::Heart:
            return p.heart;
        case Ink::Temp:
            return p.temp;
        case Ink::OnAccent:
            return p.onAccent;
        case Ink::Track:
            return p.track;
        case Ink::Mask:
            return 0x000000;
    }
    return p.text;
}

}  // namespace hb::ui
