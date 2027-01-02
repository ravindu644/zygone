#!/usr/bin/env python3
# Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes src/clawd/cantarell.h: the splash's type, Cantarell (SIL Open Font License, see
src/clawd/OFL-Cantarell.txt), as 8-bit coverage masks, so the phone needs no font library.

And the penguin of the app's tile, app/res/drawable/tile.xml, as one more.

usage, from the top of the repository: scripts/splash-font.py REGULAR.otf BOLD.otf > src/clawd/cantarell.h
Fedora: /usr/share/fonts/abattis-cantarell-fonts/Cantarell-{Regular,Bold}.otf

Each mask is run-length coded: pairs of (run, coverage), a run of 1 to 255 pixels."""
import re
import sys
from PIL import Image, ImageChops, ImageDraw, ImageFont

TEXT_SIZE = 48  # pixels to the em; the splash scales from here
NAME_SIZE = 160
NAME = "Zygone"
# The menu's values ("100%", "90\u00b0") and the titles of its tabs are drawn up to about 120
# pixels tall: from masks this large they are only ever made smaller, which keeps them sharp.
VALUE_SIZE = 128
VALUE = "0123456789%\u00b0" + "".join(sorted(set("ScreenRotationInputAndroidMore")))
# 55 by 68 u in the menu, on a glass 1440 wide: the same.
PENGUIN_HEIGHT = 272


def mask(font, text):
    left, top, right, bottom = font.getbbox(text, anchor="ls")
    image = Image.new("L", (max(right - left, 1), max(bottom - top, 1)), 0)
    ImageDraw.Draw(image).text((-left, -top), text, font=font, fill=255, anchor="ls")
    return left, top, image


def penguin():
    """tile.xml's one path of straight lines, even-odd: each closed part turns over what is under it."""
    path = re.search(r'pathData="([^"]*)"', open("app/res/drawable/tile.xml").read())[1]
    parts = [[tuple(float(n) for n in point.split()) for point in re.split("[ML]", part) if point]
             for part in re.split("[zZ]", path) if part.strip()]
    left, top = (min(p[i] for part in parts for p in part) for i in (0, 1))
    right, bottom = (max(p[i] for part in parts for p in part) for i in (0, 1))
    scale = PENGUIN_HEIGHT / (bottom - top)
    size = (round((right - left) * scale), PENGUIN_HEIGHT)
    image = Image.new("1", (size[0] * 8, size[1] * 8), 0)
    for part in parts:
        one = Image.new("1", image.size, 0)
        ImageDraw.Draw(one).polygon([((x - left) * scale * 8, (y - top) * scale * 8) for x, y in part], fill=1)
        image = ImageChops.logical_xor(image, one)
    return image.convert("L").resize(size, Image.Resampling.BOX)


def rle(image):
    out, data = [], list(image.tobytes())
    i = 0
    while i < len(data):
        run = 1
        while i + run < len(data) and run < 255 and data[i + run] == data[i]:
            run += 1
        out += [run, data[i]]
        i += run
    return out


def array(name, values):
    lines = [", ".join(str(v) for v in values[i:i + 24]) for i in range(0, len(values), 24)]
    return "static const uint8_t %s[] = {\n    %s};\n" % (name, ",\n    ".join(lines))


def main():
    regular = ImageFont.truetype(sys.argv[1], TEXT_SIZE)
    bold = ImageFont.truetype(sys.argv[2], NAME_SIZE)
    ascent, descent = regular.getmetrics()
    glyphs, data = [], []
    for code in range(32, 127):
        left, top, image = mask(regular, chr(code))
        glyphs.append((round(regular.getlength(chr(code)) * 64), left, top, image.width,
                       image.height, len(data)))
        data += rle(image)
    big = ImageFont.truetype(sys.argv[1], VALUE_SIZE)
    values, value_data = [], []
    for c in VALUE:
        left, top, image = mask(big, c)
        values.append((round(big.getlength(c) * 64), left, top, image.width, image.height,
                       len(value_data)))
        value_data += rle(image)
    left, top, name = mask(bold, NAME)
    print("/* Made by scripts/splash-font.py from Cantarell (SIL Open Font License,\n"
          " * src/clawd/OFL-Cantarell.txt). Do not edit. */")
    print("#ifndef ZG_CANTARELL_H\n#define ZG_CANTARELL_H\n\n#include <stdint.h>\n")
    print("#define TEXT_SIZE %d\n#define TEXT_ASCENT %d\n#define TEXT_DESCENT %d" %
          (TEXT_SIZE, ascent, descent))
    print("#define NAME_SIZE %d\n#define NAME_WIDTH %d\n#define NAME_HEIGHT %d" %
          (NAME_SIZE, name.width, name.height))
    print("#define NAME_TOP %d /* of the mask, from the baseline */\n" % top)
    print("/* For ' ' to '~'. advance is in 64ths of a pixel; left and top place the mask\n"
          " * from the pen on the baseline. */")
    print("static const struct glyph {\n  int16_t advance, left, top, width, height;\n"
          "  uint32_t at; /* in text_masks */\n} glyphs[95] = {")
    for g in glyphs:
        print("    {%d, %d, %d, %d, %d, %d}," % g)
    print("};\n")
    print(array("text_masks", data))
    print("/* The same at VALUE_SIZE for the digits, %, the degree sign, which C strings\n"
          " * here write as \\xb0, and the letters of the menu's titles. */")
    print("#define VALUE_SIZE %d\nstatic const char value_chars[] =\n    \"0123456789%%\\xb0\" \"%s\";" %
          (VALUE_SIZE, VALUE[12:]))
    print("static const struct glyph value_glyphs[%d] = {" % len(values))
    for g in values:
        print("    {%d, %d, %d, %d, %d, %d}," % g)
    print("};\n")
    print(array("value_masks", value_data))
    print(array("name_mask", rle(name)))
    egg = penguin()
    print("#define PENGUIN_WIDTH %d\n#define PENGUIN_HEIGHT %d" % egg.size)
    print(array("penguin_mask", rle(egg)))
    print("#endif")


main()
