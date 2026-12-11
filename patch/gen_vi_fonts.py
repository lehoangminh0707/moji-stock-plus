#!/usr/bin/env python3
"""Generate LVGL v9 Vietnamese fonts (4bpp uncompressed) using FreeType + Lato."""
from __future__ import annotations

import ctypes
from pathlib import Path

FT_LOAD_RENDER = 4

LATO_SEMIBOLD = "/usr/share/fonts/truetype/lato/Lato-Semibold.ttf"
LATO_BOLD = "/usr/share/fonts/truetype/lato/Lato-Bold.ttf"


def vietnamese_codepoints() -> list[int]:
    cps = set(range(0x20, 0x7F))
    cps.update([0x00B0, 0x00B7, 0x2013, 0x2022])
    cps.update([
        0x00C0, 0x00C1, 0x00C2, 0x00C3, 0x00C8, 0x00C9, 0x00CA, 0x00CC, 0x00CD,
        0x00D2, 0x00D3, 0x00D4, 0x00D5, 0x00D9, 0x00DA, 0x00DD,
        0x00E0, 0x00E1, 0x00E2, 0x00E3, 0x00E8, 0x00E9, 0x00EA, 0x00EC, 0x00ED,
        0x00F2, 0x00F3, 0x00F4, 0x00F5, 0x00F9, 0x00FA, 0x00FD,
        0x0102, 0x0103, 0x0110, 0x0111, 0x0128, 0x0129, 0x0168, 0x0169,
        0x01A0, 0x01A1, 0x01AF, 0x01B0,
    ])
    cps.update(range(0x1EA0, 0x1EFA))
    return sorted(cps)


def numeric_clock_codepoints() -> list[int]:
    chars = " 0123456789:-+.,°C%/"
    return sorted({ord(c) for c in chars})


class FreeTypeRenderer:
    def __init__(self, font_path: str, pixel_size: int) -> None:
        self.ft = ctypes.CDLL("libfreetype.so.6")
        self.lib = ctypes.c_void_p()
        if self.ft.FT_Init_FreeType(ctypes.byref(self.lib)) != 0:
            raise RuntimeError("FT_Init_FreeType failed")
        self.face = ctypes.c_void_p()
        if self.ft.FT_New_Face(self.lib, font_path.encode("utf-8"), 0, ctypes.byref(self.face)) != 0:
            raise RuntimeError(f"FT_New_Face failed for {font_path}")
        if self.ft.FT_Set_Pixel_Sizes(self.face, 0, pixel_size) != 0:
            raise RuntimeError(f"FT_Set_Pixel_Sizes failed for size {pixel_size}")

    def render_glyph(self, cp: int) -> dict:
        if self.ft.FT_Load_Char(self.face, cp, FT_LOAD_RENDER) != 0:
            raise RuntimeError(f"FT_Load_Char failed for U+{cp:04X}")
        fw = (ctypes.c_uint64 * 30).from_address(self.face.value)
        slot_addr = fw[19]
        adv_x = ctypes.c_int64.from_address(slot_addr + 128).value
        rows = ctypes.c_uint32.from_address(slot_addr + 152).value
        width = ctypes.c_uint32.from_address(slot_addr + 156).value
        pitch = ctypes.c_int32.from_address(slot_addr + 160).value
        buf = ctypes.c_uint64.from_address(slot_addr + 168).value
        bleft = ctypes.c_int32.from_address(slot_addr + 192).value
        btop = ctypes.c_int32.from_address(slot_addr + 196).value

        nibbles: list[int] = []
        if rows > 0 and width > 0 and buf != 0:
            abs_pitch = abs(pitch)
            for r in range(rows):
                row_addr = buf + r * abs_pitch
                row_bytes = (ctypes.c_uint8 * width).from_address(row_addr)
                for px in row_bytes:
                    nibbles.append(min(15, (px * 15 + 127) // 255))

        packed = bytearray()
        for i in range(0, len(nibbles), 2):
            hi = nibbles[i]
            lo = nibbles[i + 1] if i + 1 < len(nibbles) else 0
            packed.append((hi << 4) | lo)

        adv_w = int(round((adv_x / 64.0) * 16.0))
        ofs_x = bleft if (width > 0 and rows > 0) else 0
        ofs_y = (btop - rows) if (width > 0 and rows > 0) else 0

        return {
            "cp": cp,
            "adv_w": adv_w,
            "box_w": width,
            "box_h": rows,
            "ofs_x": ofs_x,
            "ofs_y": ofs_y,
            "btop": btop if (width > 0 and rows > 0) else 0,
            "bitmap": bytes(packed),
        }


def build_cmaps(codepoints: list[int]) -> list[dict]:
    # Partition codepoints into contiguous runs (length >= 8 -> FORMAT0_TINY)
    # and sparse buckets (max relative <= 0xFFFF -> SPARSE_TINY).
    runs: list[list[int]] = []
    cur: list[int] = []
    for cp in codepoints:
        if not cur or cp == cur[-1] + 1:
            cur.append(cp)
        else:
            runs.append(cur)
            cur = [cp]
    if cur:
        runs.append(cur)

    cmaps: list[dict] = []
    sparse_buf: list[int] = []
    gid = 1

    def flush_sparse() -> None:
        nonlocal sparse_buf, gid
        if not sparse_buf:
            return
        start = sparse_buf[0]
        end = sparse_buf[-1]
        cmaps.append({
            "type": "LV_FONT_FMT_TXT_CMAP_SPARSE_TINY",
            "range_start": start,
            "range_length": end - start + 1,
            "glyph_id_start": gid,
            "unicode_list": [c - start for c in sparse_buf],
        })
        gid += len(sparse_buf)
        sparse_buf = []

    for run in runs:
        if len(run) >= 8:
            flush_sparse()
            cmaps.append({
                "type": "LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY",
                "range_start": run[0],
                "range_length": len(run),
                "glyph_id_start": gid,
                "unicode_list": None,
            })
            gid += len(run)
        else:
            if sparse_buf and (run[-1] - sparse_buf[0]) > 65535:
                flush_sparse()
            sparse_buf.extend(run)
    flush_sparse()
    return cmaps


def generate_font_c(name: str, font_path: str, size: int, codepoints: list[int], out_path: Path) -> None:
    renderer = FreeTypeRenderer(font_path, size)
    glyphs = [renderer.render_glyph(cp) for cp in codepoints]
    cmaps = build_cmaps(codepoints)

    max_top = max((g["btop"] for g in glyphs), default=size)
    min_bottom = min((g["ofs_y"] for g in glyphs), default=0)
    base_line = max(0, -min_bottom)
    line_height = max_top + base_line

    guard = name.upper()
    lines: list[str] = [
        f"/* Auto-generated LVGL 9.5 4bpp Vietnamese font: {name} ({size}px) */",
        '#include "lvgl.h"',
        "",
        f"#ifndef {guard}",
        f"#define {guard} 1",
        "#endif",
        "",
        f"#if {guard}",
        "",
        "static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {",
    ]

    bitmap_index = 0
    dsc_entries: list[str] = [
        "    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0}"
    ]
    for g in glyphs:
        cp = g["cp"]
        ch_repr = chr(cp) if cp != 0x5C and cp != 0x2A and cp != 0x2F else f"U+{cp:04X}"
        lines.append(f"    /* U+{cp:04X} ({ch_repr}) */")
        bm = g["bitmap"]
        for i in range(0, len(bm), 12):
            chunk = ", ".join(f"0x{b:02x}" for b in bm[i:i + 12])
            lines.append(f"    {chunk},")
        dsc_entries.append(
            f"    {{.bitmap_index = {bitmap_index}, .adv_w = {g['adv_w']}, "
            f".box_w = {g['box_w']}, .box_h = {g['box_h']}, "
            f".ofs_x = {g['ofs_x']}, .ofs_y = {g['ofs_y']}}}"
        )
        bitmap_index += len(bm)

    if bitmap_index == 0:
        lines.append("    0x00")
    lines.extend([
        "};",
        "",
        "static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {",
        ",\n".join(dsc_entries),
        "};",
        "",
    ])

    for idx, cm in enumerate(cmaps):
        if cm["unicode_list"] is not None:
            vals = ", ".join(f"0x{v:x}" for v in cm["unicode_list"])
            lines.append(f"static const uint16_t unicode_list_{idx}[] = {{{vals}}};")
    if any(cm["unicode_list"] is not None for cm in cmaps):
        lines.append("")

    lines.append("static const lv_font_fmt_txt_cmap_t cmaps[] = {")
    for idx, cm in enumerate(cmaps):
        ulist = f"unicode_list_{idx}" if cm["unicode_list"] is not None else "NULL"
        llen = len(cm["unicode_list"]) if cm["unicode_list"] is not None else 0
        lines.extend([
            "    {",
            f"        .range_start = {cm['range_start']}, .range_length = {cm['range_length']}, "
            f".glyph_id_start = {cm['glyph_id_start']},",
            f"        .unicode_list = {ulist}, .glyph_id_ofs_list = NULL, "
            f".list_length = {llen}, .type = {cm['type']}",
            "    },",
        ])
    lines.extend([
        "};",
        "",
        "static const lv_font_fmt_txt_dsc_t font_dsc = {",
        "    .glyph_bitmap = glyph_bitmap,",
        "    .glyph_dsc = glyph_dsc,",
        "    .cmaps = cmaps,",
        "    .kern_dsc = NULL,",
        "    .kern_scale = 0,",
        f"    .cmap_num = {len(cmaps)},",
        "    .bpp = 4,",
        "    .kern_classes = 0,",
        "    .bitmap_format = 0,",
        "};",
        "",
        f"const lv_font_t {name} = {{",
        "    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,",
        "    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,",
        f"    .line_height = {line_height},",
        f"    .base_line = {base_line},",
        "    .subpx = LV_FONT_SUBPX_NONE,",
        "    .underline_position = -2,",
        "    .underline_thickness = 1,",
        "    .dsc = &font_dsc,",
        "    .fallback = NULL,",
        "    .user_data = NULL,",
        "};",
        "",
        f"#endif /* {guard} */",
        "",
    ])

    out_path.write_text("\n".join(lines), encoding="utf-8")
    print(f"Generated {out_path} ({len(glyphs)} glyphs, {bitmap_index} bitmap bytes, line_h={line_height}, base={base_line})")


def main() -> None:
    out_dir = Path(__file__).resolve().parent / "fonts"
    out_dir.mkdir(parents=True, exist_ok=True)
    vi_cps = vietnamese_codepoints()
    num_cps = numeric_clock_codepoints()

    generate_font_c("moji_font_vi_14", LATO_SEMIBOLD, 14, vi_cps, out_dir / "moji_font_vi_14.c")
    generate_font_c("moji_font_vi_18", LATO_BOLD, 18, vi_cps, out_dir / "moji_font_vi_18.c")
    generate_font_c("moji_font_vi_24", LATO_BOLD, 24, vi_cps, out_dir / "moji_font_vi_24.c")
    generate_font_c("moji_font_vi_32", LATO_BOLD, 32, num_cps, out_dir / "moji_font_vi_32.c")
    generate_font_c("moji_font_vi_44", LATO_BOLD, 44, num_cps, out_dir / "moji_font_vi_44.c")
    generate_font_c("moji_font_vi_50", LATO_BOLD, 50, num_cps, out_dir / "moji_font_vi_50.c")

    header = "\n".join([
        "#ifndef MOJI_FONTS_H_",
        "#define MOJI_FONTS_H_",
        "",
        "#include <lvgl.h>",
        "",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "",
        "LV_FONT_DECLARE(moji_font_vi_14);",
        "LV_FONT_DECLARE(moji_font_vi_18);",
        "LV_FONT_DECLARE(moji_font_vi_24);",
        "LV_FONT_DECLARE(moji_font_vi_32);",
        "LV_FONT_DECLARE(moji_font_vi_44);",
        "LV_FONT_DECLARE(moji_font_vi_50);",
        "",
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "",
        "#endif /* MOJI_FONTS_H_ */",
        "",
    ])
    (out_dir / "moji_fonts.h").write_text(header, encoding="utf-8")


if __name__ == "__main__":
    main()
