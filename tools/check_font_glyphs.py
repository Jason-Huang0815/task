#!/usr/bin/env python3
"""Verify generated LVGL glyphs cover the UI text and representative widths."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FONT_DIR = ROOT / 'components/hb_ui/src/fonts'


def glyphs(name):
    source = (FONT_DIR / f'{name}.c').read_text(encoding='utf-8')
    codepoints = re.findall(r'/\* U\+([0-9A-F]+) ', source)
    widths = [int(w) for w in re.findall(r'\.adv_w = (\d+)', source)][1:]
    assert len(codepoints) == len(widths), name
    return {chr(int(cp, 16)): (w + 15) // 16 for cp, w in zip(codepoints, widths)}


def width(font, text):
    return sum(font[char] for char in text)


def main():
    ui = ROOT / 'components/hb_ui/src'
    files = [*(ROOT / 'components/hb_app/src/screens').glob('*.cpp'),
             ui / 'palette.cpp', ui / 'model.cpp', ui / 'ui_service.cpp', ui / 'dialog.cpp']
    strings = [literal for p in files for literal in
               re.findall(r'"([^"\n]*)"', p.read_text(encoding='utf-8'))]
    required = {char for literal in strings for char in literal if ord(char) > 127}
    required.update(' 0123456789%:./+-SpO2kcalmPPG')
    for size in (16, 20, 26):
        cn = glyphs(f'hb_font_cn_{size}')
        missing = required - cn.keys()
        assert not missing, f'CN {size}: {sorted(missing)}'
        print(f'CN {size}: {len(required)} required glyphs present')

    cn16, cn20 = glyphs('hb_font_cn_16'), glyphs('hb_font_cn_20')
    num48, num112 = glyphs('hb_font_num_48'), glyphs('hb_font_num_112')
    for font in (num48, num112):
        assert set('0123456789:.-') <= font.keys()
    checks = [
        (cn20, '莫兰迪暮色', 106), (cn20, '奶娃', 106),
        (cn20, '120 分钟', 100), (cn20, '稍后 10 分钟', 176),
        (cn16, '24:00', 59), (cn16, '次/分', 56),
        (num48, '65535', 200), (num48, '-327.6', 200),
        (num48, '4294967.29', 272),
        (num112, '23:59', 408), (num112, '65535', 396),
        (num112, '-327.6', 436),
    ]
    for font, text, slot in checks:
        advance = width(font, text)
        assert advance <= slot, f'{text}: {advance} px > {slot} px'
        print(f'{text}: {advance}/{slot} px')


if __name__ == '__main__':
    main()
