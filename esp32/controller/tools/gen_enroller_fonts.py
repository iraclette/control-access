"""Makes lib/enroller_core/src/fonts.{h,cpp}: the enroller's letters as small pictures.

Needs Pillow and the Noto Sans fonts (SIL Open Font License). Only run it again to change a
size or add characters: python tools/gen_enroller_fonts.py
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

NOTO = Path("/usr/share/fonts/noto")
OUT = Path(__file__).parent.parent / "lib/enroller_core/src"
GEORGIAN = [chr(c) for c in range(0x10D0, 0x10F1)]
ASCII = [chr(c) for c in range(32, 127)]
FONTS = [("SMALL", 18, "Medium", ASCII + GEORGIAN), ("TITLE", 24, "Bold", ASCII + GEORGIAN), ("BIG", 80, "Bold", list("0123456789"))]

code, offsets = [], []
for name, size, weight, chars in FONTS:
    latin = ImageFont.truetype(NOTO / f"NotoSans-{weight}.ttf", size)
    georgian = ImageFont.truetype(NOTO / f"NotoSansGeorgian-{weight}.ttf", size)
    glyphs, data = [], bytearray()
    for ch in sorted(chars):
        font = georgian if ord(ch) > 0x1000 else latin
        x0, y0, x1, y1 = font.getbbox(ch, anchor="ls")
        w, h = max(x1 - x0, 0), max(y1 - y0, 0)
        glyphs.append(f"{{{ord(ch)},{len(data)},{w},{h},{x0},{y0},{round(font.getlength(ch))}}}")
        if w and h:
            im = Image.new("L", (w, h))
            ImageDraw.Draw(im).text((-x0, -y0), ch, font=font, fill=255, anchor="ls")
            px = [p * 15 // 255 if p < 255 else 15 for p in im.tobytes()]
            px += [0] * (len(px) % 2)
            data += bytes(px[i] << 4 | px[i + 1] for i in range(0, len(px), 2))
    rows = "\n".join(",".join(map(str, data[i:i + 32])) + "," for i in range(0, len(data), 32))
    code.append(f"static const uint8_t {name}_ALPHA[] = {{\n{rows}\n}};\nstatic const Glyph {name}_GLYPHS[] = {{\n" + ",\n".join(glyphs)
                + f"\n}};\nextern const Font FONT_{name} = {{{name}_GLYPHS, {len(glyphs)}, {name}_ALPHA, {size}}};\n")
    print(name, len(glyphs), "characters,", len(data), "bytes")

note = "// Made by tools/gen_enroller_fonts.py from Noto Sans (SIL Open Font License). Don't edit.\n"
(OUT / "fonts.h").write_text(note + '#pragma once\n#include "canvas.h"\n\nnamespace enroller {\nextern const Font ' + ", ".join(f"FONT_{f[0]}" for f in FONTS) + ";\n}\n")
(OUT / "fonts.cpp").write_text(note + '#include "fonts.h"\n\nnamespace enroller {\n\n' + "\n".join(code) + "\n}  // namespace enroller\n")
