"""Builds the PlayStation's font: platform_psx/models/font.bin.

    python cpp/tools/psx_font.py            (needs only Python's standard library)

The glyphs are the PC's own, read from the table in engine/src/font.cpp, with the shadow already drawn
in, so that a character is one sprite. The four symbols on the pad's buttons follow them. The layout is
described in platform_psx/src/font_format.hpp.
"""
import os
import re
import struct

CPP = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
OUT = os.path.join(CPP, "platform_psx", "models", "font.bin")

FIRST, COUNT = 32, 100                 # psx::font: ASCII 32..127, then the symbols
CELL_W, CELL_H, COLUMNS = 8, 12, 16    # pixels; glyphs start at their cell's left edge
WIDTH, HEIGHT = CELL_W * COLUMNS, CELL_H * -(-COUNT // COLUMNS)
INK, SHADOW = 1, 2                     # 0 is transparent

SYMBOLS = [
    ["#.....#", ".#...#.", "..#.#..", "...#...", "..#.#..", ".#...#.", "#.....#"],  # Cross
    ["#######", "#.....#", "#.....#", "#.....#", "#.....#", "#.....#", "#######"],  # Square
    ["..###..", ".#...#.", "#.....#", "#.....#", "#.....#", ".#...#.", "..###.."],  # Circle
    ["...#...", "...#...", "..#.#..", "..#.#..", ".#...#.", ".#...#.", "#######"],  # Triangle
]


def glyphs():
    source = open(os.path.join(CPP, "engine", "src", "font.cpp"), encoding="utf-8").read()
    table = source[source.index("const Glyph Glyphs[] = {"):source.index("// clang-format on")]
    out = {}
    for name, rows in re.findall(r"^    \{'(\\x7f|\\.|[^\\])', \{(.*)\}\},$", table, re.M):
        code = 127 if name == "\\x7f" else ord(name[-1])
        out[code] = re.findall(r'"([.#]*)"', rows)
    missing = set(range(FIRST, 128)) - set(out)
    assert not missing, "no glyph for %s" % sorted(missing)
    return [out[c] for c in range(FIRST, 128)] + SYMBOLS


def main():
    pixels = [[0] * WIDTH for _ in range(HEIGHT)]
    advance = []
    for i, rows in enumerate(glyphs()):
        ink = [(x, y) for y, row in enumerate(rows) for x, c in enumerate(row) if c == "#"]
        if not ink:
            advance.append(3)  # as the PC's space
            continue
        left = min(x for x, _ in ink)
        advance.append(max(x for x, _ in ink) - left + 2)
        cx, cy = i % COLUMNS * CELL_W, i // COLUMNS * CELL_H
        for value, d in ((SHADOW, 1), (INK, 0)):
            for x, y in ink:
                pixels[cy + y + d][cx + x - left + d] = value
    colors = [0, 0x7FFF, 0x0421] + [0] * 13  # the PlayStation's black would be transparent
    data = bytes(advance) + b"".join(bytes(r[x] | r[x + 1] << 4 for x in range(0, WIDTH, 2)) for r in pixels) + struct.pack("<16H", *colors)
    with open(OUT, "wb") as f:
        f.write(data)
    print("%d glyphs, %d bytes" % (len(advance), len(data)))


if __name__ == "__main__":
    main()
