#include "ui/palette.h"

namespace hb::ui {
namespace {

// 六套预设：每套只给 8 个颜色 + 2 个辅助色，页面只认 Ink 令牌。
// 取色原则：低饱和背景、单一强调色、文字与背景对比度 ≥ 7:1（浅色盘 ≥ 10:1）。
const Palette kPalettes[] = {
    // 深夜青：冷灰底 + 青绿强调，最稳的默认盘
    {"深夜青", true, 0x0A0E16, 0x101724, 0x1B2739, 0xEDF2F7, 0x7F8FA3, 0x5FD3C4, 0xE4737F,
     0xDDB36A, 0x0A0E16, 0x1B2739, 165},
    // 莫兰迪暮色：灰粉 + 灰紫，低对比的高级灰
    {"莫兰迪暮色", true, 0x191719, 0x221F22, 0x322D32, 0xEFE8E6, 0x9A8F8D, 0xC2A0A6,
     0xCE7B80, 0xCDA97C, 0x191719, 0x322D32, 165},
    // 赛博紫：仅用一支紫 + 一支粉，避免霓虹堆叠
    {"赛博紫", true, 0x0B0916, 0x141021, 0x251F3A, 0xF1EDFF, 0x8F86AD, 0x9B84FF, 0xFF5F86,
     0xFFC35C, 0x0B0916, 0x251F3A, 165},
    // 森林墨：墨绿底 + 薄荷绿，安静
    {"森林墨", true, 0x08120E, 0x0F1D17, 0x1C3026, 0xE7F2EA, 0x7F9C8D, 0x5AC8A0, 0xDC6F6B,
     0xD8B76A, 0x08120E, 0x1C3026, 165},
    // 暖沙：纸张感浅色盘
    {"暖沙", false, 0xF3EEE5, 0xFFFFFF, 0xE0D4C2, 0x211D16, 0x7A6C5A, 0xA05F2C, 0xAF3A45,
     0x87630F, 0xFFFFFF, 0xE8DECD, 120},
    // 奶娃：奶油底配苔绿，指标分别用苔绿、莓红、焦糖棕
    {"奶娃", false, 0xFFF5DE, 0xFFFCF2, 0xDDD2A9, 0x253323, 0x555E42, 0x356442, 0xA43D54,
     0x875518, 0xFFFFFF, 0xDBE0BD, 120},
};
static_assert(sizeof(kPalettes) / sizeof(kPalettes[0]) == static_cast<int>(PaletteId::Count));

PaletteId g_current = PaletteId::Midnight;

}  // namespace

const Palette& palette(PaletteId id) {
    const int index = static_cast<int>(id);
    if (index < 0 || index >= static_cast<int>(PaletteId::Count)) {
        return kPalettes[0];
    }
    return kPalettes[index];
}

PaletteId currentPaletteId() { return g_current; }

const Palette& currentPalette() { return palette(g_current); }

void setPalette(PaletteId id) {
    const int index = static_cast<int>(id);
    if (index >= 0 && index < static_cast<int>(PaletteId::Count)) {
        g_current = id;
    }
}

PaletteId nextPalette(PaletteId id) {
    const int index = static_cast<int>(id);
    return static_cast<PaletteId>((index + 1) % static_cast<int>(PaletteId::Count));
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
