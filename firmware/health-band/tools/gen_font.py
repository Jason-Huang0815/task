# -*- coding: utf-8 -*-
"""
生成 LVGL 8 点阵字库 (4bpp, PLAIN 位图)。

用法:
    python tools/gen_font.py <字号> <输出文件> [字符集]

    # 中文字库: 自动扫描 main/APP/ui/*.c 里的字符串字面量收集字符, 并附带全部可打印 ASCII
    python tools/gen_font.py 20 main/APP/ui/lv_font_cn_20.c

    # 数字字库: 只包含指定字符(用于表盘大号时间等)
    python tools/gen_font.py 112 main/APP/ui/lv_font_digit_112.c "0123456789:"

说明:
    - 位图 = LV_FONT_FMT_TXT_PLAIN + 4bpp, 像素 0~15 级灰度;
    - 打包方式与 LVGL 官方字库一致: **位连续**, 行与行之间不做字节对齐;
    - 只提取用到的字符, 所以字库只有几十 KB。
"""

import glob
import os
import re
import sys

from PIL import Image, ImageDraw, ImageFont

# ---------------------------------------------------------------- 基本参数
FONT_FILE = r"C:/Windows/Fonts/msyh.ttc"     # 微软雅黑
FONT_SIZE = int(sys.argv[1]) if len(sys.argv) > 1 else 20
OUT_FILE = (sys.argv[2] if len(sys.argv) > 2
            else r"E:/csu2026/code/02_health_band_ui/main/APP/ui/lv_font_cn_20.c")
CUSTOM_CHARS = sys.argv[3] if len(sys.argv) > 3 else None

SRC_DIR = r"E:/csu2026/code/02_health_band_ui/main/APP/ui"
FONT_NAME = os.path.splitext(os.path.basename(OUT_FILE))[0]

ASCII_START = 0x20
ASCII_END = 0x7E


def scan_string_chars():
    """扫描界面源文件里的字符串字面量, 收集需要显示的中文/符号。"""
    chars = set()

    for path in glob.glob(os.path.join(SRC_DIR, "*.c")):
        if os.path.basename(path).startswith("lv_font_"):
            continue
        src = open(path, encoding="utf-8").read()
        src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)     # 去块注释
        src = re.sub(r"//[^\n]*", "", src)                  # 去行注释
        for lit in re.findall(r'"((?:[^"\\]|\\.)*)"', src):
            for ch in lit:
                if ord(ch) >= 0x20 and ch != "\\":
                    chars.add(ch)

    return chars


def build_charset():
    """返回 (是否包含整段 ASCII, 需要生成的字符列表)。"""
    if CUSTOM_CHARS is not None:
        # 指定字符集时按原样全部生成(数字字库常用)
        return False, sorted(set(CUSTOM_CHARS))

    return True, sorted(c for c in scan_string_chars() if ord(c) > ASCII_END)


def pack_4bpp(img, box_w, box_h):
    """把灰度图压成 LVGL 4bpp 位图(位连续, 高位在前)。"""
    px = img.load()
    out = bytearray()
    cur = 0
    nbits = 0

    for y in range(box_h):
        for x in range(box_w):
            v = (px[x, y] * 15 + 127) // 255
            cur = (cur << 4) | (v & 0x0F)
            nbits += 4
            if nbits == 8:
                out.append(cur & 0xFF)
                cur = 0
                nbits = 0

    if nbits:
        out.append((cur << (8 - nbits)) & 0xFF)

    return bytes(out)


def render(font, ch):
    """渲染单个字符, 返回 (box_w, box_h, ofs_x, ofs_y, adv_w, 位图字节)。"""
    ascent, _descent = font.getmetrics()

    if ch == " ":
        return 0, 0, 0, 0, int(round(font.getlength(ch) * 16)), b""

    x0, y0, x1, y1 = font.getbbox(ch)
    box_w = max(0, x1 - x0)
    box_h = max(0, y1 - y0)
    adv_w = int(round(font.getlength(ch) * 16))

    if box_w == 0 or box_h == 0:
        return 0, 0, 0, 0, adv_w, b""

    ofs_x = x0
    ofs_y = ascent - y1          # 让字形底部落在基线上(见 lv_draw_sw_letter.c)

    img = Image.new("L", (box_w, box_h), 0)
    ImageDraw.Draw(img).text((-x0, -y0), ch, font=font, fill=255)

    return box_w, box_h, ofs_x, ofs_y, adv_w, pack_4bpp(img, box_w, box_h)


def c_array(data, per_line=16):
    lines = []
    for i in range(0, len(data), per_line):
        chunk = data[i:i + per_line]
        lines.append("    " + ", ".join("0x%02x" % b for b in chunk) + ",")
    return "\n".join(lines)


def main():
    has_ascii, extra_chars = build_charset()

    font = ImageFont.truetype(FONT_FILE, FONT_SIZE, index=0)
    ascent, descent = font.getmetrics()
    line_height = ascent + descent

    ascii_chars = [chr(c) for c in range(ASCII_START, ASCII_END + 1)] if has_ascii else []

    # ---------------- 渲染字形: [0]=保留, 然后 ASCII, 然后其它 ----------------
    glyphs = [(None, 0, 0, 0, 0, 0)]
    bitmap_index = [0]
    bitmap = bytearray()

    for ch in ascii_chars + extra_chars:
        w, h, ox, oy, adv, data = render(font, ch)
        bitmap_index.append(len(bitmap))
        bitmap.extend(data)
        glyphs.append((ch, w, h, ox, oy, adv))

    total = len(glyphs)
    desc = "ASCII %d + 其它 %d" % (len(ascii_chars), len(extra_chars))

    out = []
    out.append("/**")
    out.append(" ****************************************************************************************************")
    out.append(" * @file        %s.c" % FONT_NAME)
    out.append(" * @brief       点阵字库(由 tools/gen_font.py 自动生成, 请勿手工修改)")
    out.append(" * @note        4bpp, 位连续打包; 字形 %d 个(%s)" % (total, desc))
    out.append(" *              源字体: %s, 字号: %d px" % (os.path.basename(FONT_FILE), FONT_SIZE))
    out.append(" ****************************************************************************************************")
    out.append(" */")
    out.append("")
    out.append('#include "lvgl.h"')
    out.append("")
    out.append("#if 1")
    out.append("")
    out.append("/* 所有字形的位图数据(4bpp, 位连续) */")
    out.append("static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {")
    out.append(c_array(bytes(bitmap)))
    out.append("};")
    out.append("")

    if extra_chars:
        range_start = ord(extra_chars[0])
        range_len = ord(extra_chars[-1]) - range_start + 1
        out.append("/* 非 ASCII 字符相对 range_start 的偏移 */")
        out.append("static const uint16_t unicode_list_1[] = {")
        vals = [ord(c) - range_start for c in extra_chars]
        for i in range(0, len(vals), 12):
            out.append("    " + ", ".join(str(v) for v in vals[i:i + 12]) + ",")
        out.append("};")
        out.append("")

    out.append("/* 字形描述: bitmap_index / 步进宽度(*16) / 宽 / 高 / x 偏移 / y 偏移 */")
    out.append("static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {")
    out.append("    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0},")
    for (ch, w, h, ox, oy, adv), bi in zip(glyphs[1:], bitmap_index[1:]):
        out.append("    {.bitmap_index = %d, .adv_w = %d, .box_w = %d, .box_h = %d, .ofs_x = %d, .ofs_y = %d},"
                   % (bi, adv, w, h, ox, oy))
    out.append("};")
    out.append("")

    out.append("/* 字符映射表 */")
    out.append("static const lv_font_fmt_txt_cmap_t cmaps[] = {")
    cmap_num = 0
    if has_ascii:
        out.append("    {")
        out.append("        .range_start = %d, .range_length = %d, .glyph_id_start = 1,"
                   % (ASCII_START, ASCII_END - ASCII_START + 1))
        out.append("        .unicode_list = NULL, .glyph_id_ofs_list = NULL, .list_length = 0,")
        out.append("        .type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY")
        out.append("    },")
        cmap_num += 1

    if extra_chars:
        first_gid = (len(ascii_chars) + 1) if has_ascii else 1
        out.append("    {")
        out.append("        .range_start = %d, .range_length = %d, .glyph_id_start = %d,"
                   % (range_start, range_len, first_gid))
        out.append("        .unicode_list = unicode_list_1, .glyph_id_ofs_list = NULL, .list_length = %d,"
                   % len(extra_chars))
        out.append("        .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY")
        out.append("    }")
        cmap_num += 1

    if has_ascii and not extra_chars:
        out[-1] = out[-1].rstrip(",")        # 去掉最后一个逗号

    out.append("};")
    out.append("")
    out.append("/* 字形缓存(LVGL 8 需要) */")
    out.append("static lv_font_fmt_txt_glyph_cache_t cache;")
    out.append("")
    out.append("static const lv_font_fmt_txt_dsc_t font_dsc = {")
    out.append("    .glyph_bitmap = glyph_bitmap,")
    out.append("    .glyph_dsc = glyph_dsc,")
    out.append("    .cmaps = cmaps,")
    out.append("    .kern_dsc = NULL,")
    out.append("    .kern_scale = 0,")
    out.append("    .cmap_num = %d," % cmap_num)
    out.append("    .bpp = 4,")
    out.append("    .kern_classes = 0,")
    out.append("    .bitmap_format = 0,")
    out.append("    .cache = &cache")
    out.append("};")
    out.append("")
    out.append("const lv_font_t %s = {" % FONT_NAME)
    out.append("    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,")
    out.append("    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,")
    out.append("    .line_height = %d," % line_height)
    out.append("    .base_line = %d," % descent)
    out.append("    .subpx = LV_FONT_SUBPX_NONE,")
    out.append("    .underline_position = -2,")
    out.append("    .underline_thickness = 1,")
    out.append("    .dsc = &font_dsc")
    out.append("};")
    out.append("")
    out.append("#endif")
    out.append("")

    with open(OUT_FILE, "w", encoding="utf-8") as f:
        f.write("\n".join(out))

    print("%s: 字形 %d (%s), 位图 %d B, line_height %d, base_line %d"
          % (os.path.basename(OUT_FILE), total, desc, len(bitmap), line_height, descent))


if __name__ == "__main__":
    main()
