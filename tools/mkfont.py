#!/usr/bin/env python3
"""The overlay's glyphs: python tools/mkfont.py <DejaVuSans-Bold.ttf>   -> src/port/font.h"""
import pathlib, sys
from PIL import Image, ImageDraw, ImageFont
CHARS = " .0123456789ACFIPSTUWms"
out = ["// Made by tools/mkfont.py from DejaVu Sans Bold: Copyright (c) 2003 by Bitstream, Inc.; DejaVu changes are in the public domain",
       "#pragma once", "#include <stdint.h>", f'static const char FONT_CHARS[] = "{CHARS}";', "typedef struct { uint8_t w, h, step[%d]; const uint8_t *a; } font_t;      // a: h rows of w for each glyph, 0 to 16" % len(CHARS)]
for name, size in (("SMALL", 11), ("LARGE", 21)):
    f = ImageFont.truetype(sys.argv[1], size); box = f.getbbox("0A"); top, h = box[1], box[3] - box[1]
    w = max(f.getbbox(c)[2] for c in CHARS) + 1; a = []
    for c in CHARS:
        i = Image.new("L", (w, h)); ImageDraw.Draw(i).text((0, -top), c, 255, f); a += [(v * 16 + 127) // 255 for v in i.tobytes()]
    out.append(f"static const uint8_t {name}_A[] = {{"); out += ["    " + ",".join(map(str, a[i:i + 48])) + "," for i in range(0, len(a), 48)]; out.append("};")
    out.append(f"static const font_t {name} = {{ {w}, {h}, {{ {', '.join(str(round(f.getlength(c))) for c in CHARS)} }}, {name}_A }};")
(pathlib.Path(__file__).parent.parent / "src/port/font.h").write_text("\n".join(out) + "\n", newline="\n")
