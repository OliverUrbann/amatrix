#!/usr/bin/env python3
"""The Amiga client's pictures for the GTK client.

  gtk_art.py gui/amatrix.c OUT_DIR

OUT_DIR/art.c: the tool bar pictures (drawn as text in gui/amatrix.c) and the
program icon (tools/amiga-package/icon_art.py), as ARGB arrays;
OUT_DIR/amatrix.png: the program icon for the desktop entry (96x96).
"""
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "amiga-package"))
import icon_art  # noqa: E402

NAMES = ("up", "invite", "leave", "react", "reply", "edit", "trash", "attach", "info")


# drawn here in the same way: buttons only the GTK client has (its room list)
OWN = {
    "newchat": """..kkkkkkkkkk....
.kwwwwwwwwwwk...
kwwwwwwwwwwwlk..
kwwwwwwwwwwwlkd.
kwwkkwkkwkkwlkd.
kwwkkwkkwkkwlkd.
kwwwwwwwwwwwlkd.
kwwwwwwwwwwwlkd.
.kwwwwwwwwkkkkk.
..kkwwwkkkkwwk..
...kwwkddkkwwkkk
...kwkd.kwwwwwwk
...kkd..kwwwwwwk
...kd...kkkwwkkk
..........kwwkd.
..........kkkkd.""",
    "newroom": """...kkkk..kkkk...
..kffffkkwwffk..
..kffffkkffffk..
...kffkddkffkd..
..kkkkkkkkkkkk..
.kbbbbbkGGGGGGk.
kbbbbbbBkGGGGGGk
kbbbbbbBkGGGGGGk
kbbbbbbBkGkkkkkk
kbbbbbbBkGkwwkGk
kBBBBBBBkkkwwkkk
kkkkkkkkkwwwwwwk
.dddddddkwwwwwwk
........kkkwwkkk
..........kwwkd.
..........kkkkd.""",
    "menu": """................
.kkkkkkkkkkkkk..
.kwwwwwwwwwwlkd.
.kkkkkkkkkkkkkd.
..dddddddddddddd
.kkkkkkkkkkkkk..
.kwwwwwwwwwwlkd.
.kkkkkkkkkkkkkd.
..dddddddddddddd
.kkkkkkkkkkkkk..
.kwwwwwwwwwwlkd.
.kkkkkkkkkkkkkd.
..dddddddddddddd
................
................
................""",
}


def main():
    src, out = sys.argv[1:3]
    text = open(src, encoding="utf-8").read()
    colours = {m.group(1): m.group(2) for m in re.finditer(r"case '(\w)': return (0x[0-9a-f]{8})UL;", text)}
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, "art.c"), "w") as f:
        f.write("/* made by tools/gtk_art.py - do not edit */\n#include <string.h>\n")
        for n in NAMES:
            m = re.search(r"art_%s\[IC\] = \{(.*?)\};" % n, text, re.S)
            rows = re.findall(r'"([^"]{16})"', m.group(1))
            assert len(rows) == 16, n
            f.write(f"static const unsigned int a_{n}[256] = {{ " + ", ".join(colours.get(c, "0") for r in rows for c in r) + " };\n")
        for n, art in OWN.items():
            rows = art.split("\n")
            assert len(rows) == 16 and all(len(r) == 16 for r in rows), n
            f.write(f"static const unsigned int a_{n}[256] = {{ " + ", ".join(colours.get(c, "0") for r in rows for c in r) + " };\n")
        f.write("const unsigned int *amx_art(const char *name)\n{\n")
        for n in (*NAMES, *OWN):
            f.write(f'    if (!strcmp(name, "{n}")) return a_{n};\n')
        f.write("    return NULL;\n}\n")
        for n, badge in (("icon", False), ("icon_new", True)):
            rows = icon_art.draw(badge=badge)
            px = [0 if p == 0 else 0xff000000 | icon_art.PAL[p][0] << 16 | icon_art.PAL[p][1] << 8 | icon_art.PAL[p][2]
                  for r in rows for p in r]
            f.write(f"const int amx_{n}_w = {len(rows[0])}, amx_{n}_h = {len(rows)};\n")
            f.write(f"const unsigned int amx_{n}[] = {{ " + ", ".join("0x%08x" % p for p in px) + " };\n")
    rows, size = icon_art.draw(), 96                       # twice as large, centred
    w, h = len(rows[0]), len(rows)
    ox, oy = (size - 2 * w) // 2, (size - 2 * h) // 2
    raw = b""
    for y in range(size):
        raw += b"\0"
        for x in range(size):
            sx, sy = (x - ox) // 2, (y - oy) // 2
            p = rows[sy][sx] if 0 <= sx < w and 0 <= sy < h else 0
            raw += bytes(icon_art.PAL[p]) + b"\xff" if p else b"\0\0\0\0"

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    with open(os.path.join(out, "amatrix.png"), "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


if __name__ == "__main__":
    main()
