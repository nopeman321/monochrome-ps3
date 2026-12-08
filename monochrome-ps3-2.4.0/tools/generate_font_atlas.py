#!/usr/bin/env python3
"""
Generate a crisp 1-bit pixel-art bitmap font C header (include/ui_font_atlas.h)
for Monochrome PS3 from Consolas Bold (15px, 1-bit monochrome, zero anti-aliasing).
Each glyph row is stored as a uint16_t bitmask for ultra-fast RLE span blitting.
"""

from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

BASE_PX = 15
FONT_CANDIDATES = [
    r"C:\Windows\Fonts\consolab.ttf",
    r"C:\Windows\Fonts\CascadiaMono.ttf",
    r"C:\Windows\Fonts\consola.ttf",
]

EXTRA_CPS = [
    0x2013,  # en dash
    0x2014,  # em dash
    0x2018,  # left single quote
    0x2019,  # right single quote
    0x201C,  # left double quote
    0x201D,  # right double quote
    0x2022,  # bullet
    0x2026,  # ellipsis
]


def find_font() -> str:
    for p in FONT_CANDIDATES:
        if Path(p).exists():
            return p
    raise FileNotFoundError("No suitable monospace TTF font found")


def render_glyph_1bit(font: ImageFont.FreeTypeFont, ch: str, ascent: int, pad: int, canvas_w: int, canvas_h: int):
    img = Image.new("1", (canvas_w, canvas_h), 0)
    draw = ImageDraw.Draw(img)
    draw.fontmode = "1"
    ox = 4
    oy = pad + ascent
    draw.text((ox, oy), ch, fill=1, font=font, anchor="ls")
    return img, ox


def main():
    font_path = find_font()
    font = ImageFont.truetype(font_path, BASE_PX)
    ascent, descent = font.getmetrics()
    line_h = ascent + descent

    pad = 4
    canvas_w = 32
    canvas_h = line_h + 16

    h_img, _ = render_glyph_1bit(font, "H", ascent, pad, canvas_w, canvas_h)
    h_bbox = h_img.getbbox()
    cap_top = (h_bbox[1] - pad) if h_bbox else 0
    cap_h = (h_bbox[3] - h_bbox[1]) if h_bbox else 11

    cps = list(range(0x20, 0x7F)) + list(range(0xA0, 0x100)) + EXTRA_CPS

    glyphs = []
    rows_u16 = []

    for cp in cps:
        ch = chr(cp)
        adv = int(round(font.getlength(ch)))
        if adv < 1:
            adv = 8

        img, ox = render_glyph_1bit(font, ch, ascent, pad, canvas_w, canvas_h)
        bbox = img.getbbox()
        if bbox is None:
            glyphs.append((0, 0, 0, 0, 0, adv))
            continue

        x0, y0, x1, y1 = bbox
        gw = min(16, x1 - x0)
        gh = y1 - y0
        bear_x = x0 - ox
        bear_y = (y0 - pad) - cap_top

        offset = len(rows_u16)
        for ry in range(y0, y1):
            mask = 0
            for rx in range(gw):
                if img.getpixel((x0 + rx, ry)):
                    mask |= (1 << rx)
            rows_u16.append(mask)

        glyphs.append((offset, gw, gh, bear_x, bear_y, adv))

    repo_root = Path(__file__).resolve().parent.parent
    out_h = repo_root / "include" / "ui_font_atlas.h"

    lines = [
        "#ifndef UI_FONT_ATLAS_H",
        "#define UI_FONT_ATLAS_H",
        "",
        "#include <stdint.h>",
        "",
        f"#define UI_FONT_ATLAS_BASE_PX   {BASE_PX}",
        f"#define UI_FONT_ATLAS_CAP_H     {cap_h}",
        f"#define UI_FONT_ATLAS_LINE_H    {line_h}",
        f"#define UI_FONT_ATLAS_GLYPHS    {len(glyphs)}",
        f"#define UI_FONT_ATLAS_ROW_COUNT {len(rows_u16)}",
        "",
        "typedef struct {",
        "    uint16_t offset;",
        "    uint8_t  w;",
        "    uint8_t  h;",
        "    int8_t   bear_x;",
        "    int8_t   bear_y;",
        "    uint8_t  adv_x;",
        "} UiFontGlyph;",
        "",
        "static const UiFontGlyph k_ui_font_glyphs[UI_FONT_ATLAS_GLYPHS] = {",
    ]

    for idx, (off, gw, gh, bx, by, adv) in enumerate(glyphs):
        cp = cps[idx]
        lines.append(
            f"    {{ {off:5d}u, {gw:2d}u, {gh:2d}u, {bx:4d}, {by:4d}, {adv:2d}u }}, /* U+{cp:04X} */"
        )

    lines.append("};")
    lines.append("")
    lines.append("static const uint16_t k_ui_font_rows[UI_FONT_ATLAS_ROW_COUNT] = {")
    for i in range(0, len(rows_u16), 12):
        chunk = ", ".join(f"0x{v:04X}u" for v in rows_u16[i:i + 12])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append("")
    lines.append("static inline int ui_font_glyph_index(uint32_t cp)")
    lines.append("{")
    lines.append("    if (cp >= 0x20u && cp <= 0x7Eu) return (int)(cp - 0x20u);")
    lines.append("    if (cp >= 0xA0u && cp <= 0xFFu) return (int)(95u + (cp - 0xA0u));")
    lines.append("    switch (cp) {")
    for i, ecp in enumerate(EXTRA_CPS):
        lines.append(f"        case 0x{ecp:04X}u: return {95 + 96 + i};")
    lines.append("        default: return (int)('?' - 0x20);")
    lines.append("    }")
    lines.append("}")
    lines.append("")
    lines.append("#endif /* UI_FONT_ATLAS_H */")
    lines.append("")

    out_h.write_text("\n".join(lines), encoding="utf-8")
    print(f"Generated 1-bit pixel atlas {out_h}: {len(glyphs)} glyphs, {len(rows_u16) * 2} bytes, cap_h={cap_h}")


if __name__ == "__main__":
    main()
