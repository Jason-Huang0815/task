# -*- coding: utf-8 -*-
"""
生成"桃心"小图标 (LVGL 1bpp ALPHA 位图), 供心率页面使用。

为什么不用字符 ♥: 微软雅黑字体里没有 U+2665 字形(生成出来是空的), 换成图片最稳。
输出:
    main/APP/ui/img_heart.c    LVGL 图像数据(32×28, LV_IMG_CF_ALPHA_1BIT, 用于单色重着色)
    _extract/heart_preview.png 预览图(放大 8 倍, 仅供检查形状)
"""
import math
import os

from PIL import Image, ImageDraw

W, H = 32, 28
OUT_C = r"E:/csu2026/code/02_health_band_ui/main/APP/ui/img_heart.c"
OUT_PNG = r"E:/csu2026/code/_extract/heart_preview.png"


def heart_points(w, h):
    """经典心形参数方程采样成多边形顶点。"""
    pts = []
    steps = 240

    for i in range(steps):
        t = 2.0 * math.pi * i / steps
        x = 16.0 * math.sin(t) ** 3
        y = (13.0 * math.cos(t) - 5.0 * math.cos(2 * t)
             - 2.0 * math.cos(3 * t) - math.cos(4 * t))

        px = w * 0.5 + x * (w / 34.0)
        py = h * 0.45 - y * (h / 34.0)
        pts.append((px, py))

    return pts


def main():
    mask = Image.new("1", (W, H), 0)
    ImageDraw.Draw(mask).polygon(heart_points(W, H), fill=1)

    # 打包成 1bpp: 每行按字节对齐, 高位在前
    row_bytes = (W + 7) // 8
    data = bytearray()

    for y in range(H):
        for b in range(row_bytes):
            byte = 0
            for bit in range(8):
                x = b * 8 + bit
                if x < W and mask.getpixel((x, y)):
                    byte |= (0x80 >> bit)
            data.append(byte)

    lines = []
    lines.append("/**")
    lines.append(" ****************************************************************************************************")
    lines.append(" * @file        img_heart.c")
    lines.append(" * @brief       桃心小图标(由 tools/gen_heart_img.py 生成, 请勿手工修改)")
    lines.append(" * @note        %d×%d, LV_IMG_CF_ALPHA_1BIT 单色位图;" % (W, H))
    lines.append(" *              显示时用 lv_obj_set_style_img_recolor() 染成心率红")
    lines.append(" ****************************************************************************************************")
    lines.append(" */")
    lines.append("")
    lines.append('#include "lvgl.h"')
    lines.append("")
    lines.append("/* 1bpp 位图: 每行 %d 字节, 高位在前, 1 = 实心 */" % row_bytes)
    lines.append("static const uint8_t heart_map[] = {")
    for i in range(0, len(data), 12):
        lines.append("    " + ", ".join("0x%02x" % b for b in data[i:i + 12]) + ",")
    lines.append("};")
    lines.append("")
    lines.append("const lv_img_dsc_t img_heart = {")
    lines.append("    .header.cf = LV_IMG_CF_ALPHA_1BIT,")
    lines.append("    .header.always_zero = 0,")
    lines.append("    .header.reserved = 0,")
    lines.append("    .header.w = %d," % W)
    lines.append("    .header.h = %d," % H)
    lines.append("    .data_size = sizeof(heart_map),")
    lines.append("    .data = heart_map,")
    lines.append("};")
    lines.append("")

    with open(OUT_C, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))

    mask.convert("L").resize((W * 8, H * 8), Image.NEAREST).save(OUT_PNG)

    print("图像 %dx%d, 数据 %d 字节, 输出 %s" % (W, H, len(data), os.path.basename(OUT_C)))


if __name__ == "__main__":
    main()
