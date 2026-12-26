#!/usr/bin/env python3
"""
build_lvgl_font.py - Tao file font C chuan LVGL v8.3.x (2-bpp hoac 4-bpp uncompressed) bang Python + Pillow.

Khong can Node.js hay lv_font_conv. Ho tro TTF/OTF chu Han, Pinyin thanh dieu va Tieng Viet.
"""

from __future__ import annotations

import argparse
from pathlib import Path
from typing import List, Tuple
from PIL import ImageFont


def clamp_int8(val: int) -> int:
    return max(-128, min(127, val))


def load_bmp_codepoints(charset_path: Path) -> List[int]:
    text = charset_path.read_text(encoding="utf-8-sig")
    cps = {ord(" "), ord("?")}
    for ch in text:
        cp = ord(ch)
        if 0x20 <= cp <= 0xFFFF:
            cps.add(cp)
    return sorted(cps)


def pack_pixels(raw_pixels: List[int], bpp: int) -> bytes:
    packed = bytearray()
    total = len(raw_pixels)
    if bpp == 4:
        for i in range(0, total, 2):
            n0 = (raw_pixels[i] * 15 + 127) // 255
            n1 = (raw_pixels[i + 1] * 15 + 127) // 255 if (i + 1 < total) else 0
            packed.append((n0 << 4) | n1)
    elif bpp == 2:
        for i in range(0, total, 4):
            p0 = (raw_pixels[i] * 3 + 127) // 255
            p1 = (raw_pixels[i + 1] * 3 + 127) // 255 if (i + 1 < total) else 0
            p2 = (raw_pixels[i + 2] * 3 + 127) // 255 if (i + 2 < total) else 0
            p3 = (raw_pixels[i + 3] * 3 + 127) // 255 if (i + 3 < total) else 0
            packed.append((p0 << 6) | (p1 << 4) | (p2 << 2) | p3)
    else:
        raise ValueError(f"Unsupported bpp={bpp}; use 2 or 4")
    return bytes(packed)


def render_glyph(font: ImageFont.FreeTypeFont, ch: str, bpp: int) -> Tuple[int, int, int, int, int, bytes]:
    """
    Render 1 ky tu sang du lieu glyph cho LVGL.
    Tra ve: (adv_w_fp4, box_w, box_h, ofs_x, ofs_y, packed_bytes)
    """
    adv_w_fp4 = max(1, min(4095, int(round(font.getlength(ch) * 16.0))))
    mask, (ox, oy) = font.getmask2(ch, mode="L", anchor="ls")
    w, h = mask.size

    if w == 0 or h == 0:
        return adv_w_fp4, 0, 0, 0, 0, b""

    raw_pixels = list(mask)
    if not any(raw_pixels):
        return adv_w_fp4, 0, 0, 0, 0, b""

    if w > 255 or h > 255:
        raise ValueError(f"Glyph '{ch}' qua lon ({w}x{h}) cho LV_FONT_FMT_TXT_LARGE == 0")

    ofs_x = clamp_int8(int(ox))
    ofs_y = clamp_int8(-int(oy + h))
    return adv_w_fp4, w, h, ofs_x, ofs_y, pack_pixels(raw_pixels, bpp)


def build_lvgl_font_c(
    font_path: Path,
    size: int,
    symbol_name: str,
    codepoints: List[int],
    output_path: Path,
    bpp: int = 4,
    allow_large: bool = False,
) -> dict:
    font = ImageFont.truetype(str(font_path), size=size)

    bitmap_buf = bytearray()
    glyph_dscs: List[Tuple[int, int, int, int, int, int]] = [
        (0, 0, 0, 0, 0, 0)  # Index 0 bat buoc la placeholder trong
    ]

    max_ascent = 0
    max_descent = 0

    for cp in codepoints:
        ch = chr(cp)
        adv_w, bw, bh, ox, oy, gbytes = render_glyph(font, ch, bpp=bpp)
        b_idx = len(bitmap_buf)
        if not allow_large and b_idx >= 1048575:
            raise ValueError(
                f"Tong du lieu bitmap ({b_idx} bytes) vuot gioi han 20-bit bitmap_index (<1MB). "
                "Hay dung --bpp 2, giam --size hoac truyen --large (cung LV_FONT_FMT_TXT_LARGE 1)."
            )
        bitmap_buf.extend(gbytes)
        glyph_dscs.append((b_idx, adv_w, bw, bh, ox, oy))

        if bw > 0 and bh > 0:
            max_ascent = max(max_ascent, bh + oy)
            max_descent = max(max_descent, max(0, -oy))

    if max_ascent == 0 and max_descent == 0:
        ascent_metric, descent_metric = font.getmetrics()
        max_ascent = max(1, int(ascent_metric))
        max_descent = max(0, int(descent_metric))

    line_height = max(1, max_ascent + max_descent)
    base_line = max(0, max_descent)

    cmaps: List[Tuple[int, int, int, List[int]]] = []
    idx = 0
    while idx < len(codepoints):
        r_start = codepoints[idx]
        gid_start = idx + 1
        u_list: List[int] = []
        while idx < len(codepoints) and (codepoints[idx] - r_start) <= 0xFFFF:
            u_list.append(codepoints[idx] - r_start)
            idx += 1
        r_len = u_list[-1] + 1
        cmaps.append((r_start, r_len, gid_start, u_list))

    lines: List[str] = [
        "/*******************************************************************************",
        f" * Size: {size} px | Bpp: {bpp} | Bit-level: uncompressed | Symbol: {symbol_name}",
        f" * Source font: {font_path.name}",
        f" * Glyphs: {len(codepoints)} | Bitmap bytes: {len(bitmap_buf)}",
        " ******************************************************************************/",
        "",
        "#ifdef LV_LVGL_H_INCLUDE_SIMPLE",
        '#include "lvgl.h"',
        "#else",
        '#include "lvgl/lvgl.h"',
        "#endif",
        "",
        "#ifndef LV_ATTRIBUTE_LARGE_CONST",
        "#define LV_ATTRIBUTE_LARGE_CONST",
        "#endif",
        "",
        f"#ifndef {symbol_name.upper()}",
        f"#define {symbol_name.upper()} 1",
        "#endif",
        "",
        f"#if {symbol_name.upper()}",
        "",
        "/*-----------------",
        " *    BITMAPS",
        " *----------------*/",
        "",
        "static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {",
    ]

    if not bitmap_buf:
        lines.append("    0x00")
    else:
        for off in range(0, len(bitmap_buf), 16):
            chunk = bitmap_buf[off : off + 16]
            hex_str = ", ".join(f"0x{b:02x}" for b in chunk)
            comma = "," if off + 16 < len(bitmap_buf) else ""
            lines.append(f"    {hex_str}{comma}")

    lines.extend([
        "};",
        "",
        "/*---------------------",
        " *  GLYPH DESCRIPTION",
        " *--------------------*/",
        "",
        "static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {",
    ])

    for i, (b_idx, adv_w, bw, bh, ox, oy) in enumerate(glyph_dscs):
        comma = "," if i + 1 < len(glyph_dscs) else ""
        lines.append(
            f"    {{.bitmap_index = {b_idx}, .adv_w = {adv_w}, .box_w = {bw}, "
            f".box_h = {bh}, .ofs_x = {ox}, .ofs_y = {oy}}}{comma}"
        )

    lines.extend([
        "};",
        "",
        "/*---------------------",
        " *  CHARACTER MAPPING",
        " *--------------------*/",
        "",
    ])

    for c_idx, (r_start, r_len, gid_start, u_list) in enumerate(cmaps):
        lines.append(f"static const uint16_t unicode_list_{c_idx}[] = {{")
        for off in range(0, len(u_list), 12):
            chunk = u_list[off : off + 12]
            vals = ", ".join(f"0x{u:04x}" for u in chunk)
            comma = "," if off + 12 < len(u_list) else ""
            lines.append(f"    {vals}{comma}")
        lines.append("};")
        lines.append("")

    lines.append("static const lv_font_fmt_txt_cmap_t cmaps[] = {")
    for c_idx, (r_start, r_len, gid_start, u_list) in enumerate(cmaps):
        comma = "," if c_idx + 1 < len(cmaps) else ""
        lines.extend([
            "    {",
            f"        .range_start = {r_start}, .range_length = {r_len}, .glyph_id_start = {gid_start},",
            f"        .unicode_list = unicode_list_{c_idx}, .glyph_id_ofs_list = NULL, .list_length = {len(u_list)}, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY",
            f"    }}{comma}",
        ])
    lines.extend([
        "};",
        "",
        "/*--------------------",
        " *  ALL CUSTOM DATA",
        " *--------------------*/",
        "",
        "static lv_font_fmt_txt_glyph_cache_t cache;",
        "static const lv_font_fmt_txt_dsc_t font_dsc = {",
        "    .glyph_bitmap = glyph_bitmap,",
        "    .glyph_dsc = glyph_dsc,",
        "    .cmaps = cmaps,",
        "    .kern_dsc = NULL,",
        "    .kern_scale = 0,",
        f"    .cmap_num = {len(cmaps)},",
        f"    .bpp = {bpp},",
        "    .kern_classes = 0,",
        "    .bitmap_format = 0,",
        "    .cache = &cache",
        "};",
        "",
        "/*-----------------",
        " *  PUBLIC FONT",
        " *----------------*/",
        "",
        f"const lv_font_t {symbol_name} = {{",
        "    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,",
        "    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,",
        f"    .line_height = {line_height},",
        f"    .base_line = {base_line},",
        "    .subpx = LV_FONT_SUBPX_NONE,",
        "    .underline_position = -2,",
        "    .underline_thickness = 1,",
        "    .dsc = &font_dsc",
        "};",
        "",
        f"#endif /*#if {symbol_name.upper()}*/",
        "",
    ])

    output_path.parent.mkdir(parents=True, exist_ok=True)
    with output_path.open("w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))

    return {
        "glyphs": len(codepoints),
        "bitmap_bytes": len(bitmap_buf),
        "line_height": line_height,
        "base_line": base_line,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Chuyen file TTF/OTF sang LVGL v8.3 C font (2-bpp / 4-bpp).")
    parser.add_argument("--font", required=True, help="Duong dan file TTF/OTF")
    parser.add_argument("--size", type=int, required=True, help="Co chu pixel")
    parser.add_argument("--bpp", type=int, default=4, choices=[2, 4], help="Do sau mau (2 hoac 4 bpp)")
    parser.add_argument("--large", action="store_true", help="Cho phep bitmap >= 1MB (can LV_FONT_FMT_TXT_LARGE 1)")
    parser.add_argument("--name", required=True, help="Ten bien const lv_font_t trong C")
    parser.add_argument("--charset-file", required=True, help="File UTF-8 chua tap ky tu")
    parser.add_argument("-o", "--output", required=True, help="Duong dan file .c dau ra")
    args = parser.parse_args()

    cps = load_bmp_codepoints(Path(args.charset_file))
    info = build_lvgl_font_c(
        font_path=Path(args.font),
        size=args.size,
        symbol_name=args.name,
        codepoints=cps,
        output_path=Path(args.output),
        bpp=args.bpp,
        allow_large=args.large,
    )
    print(
        f"[OK] {args.name} -> {args.output} | glyphs={info['glyphs']}, bpp={args.bpp}, "
        f"bitmap={info['bitmap_bytes']} bytes, line_height={info['line_height']}, base_line={info['base_line']}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
