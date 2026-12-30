# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Generates the QCOM-SmartDesk application icons (res/*.ico). Run: python tools/make_icons.py

Every icon is a rounded tile in the module colour with a white pictogram (no letter marks).
Each size is drawn on its own so that small sizes can use fewer, bolder details.
"""
import os
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "res")
SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]
SS = 8  # supersampling factor
WHITE = (255, 255, 255, 255)
FOLD = (255, 255, 255, 150)


class Canvas:
    """Drawing helper with coordinates as fractions of the tile, snapped to target pixels."""

    def __init__(self, size):
        self.size = size
        self.img = Image.new("RGBA", (size * SS, size * SS), (0, 0, 0, 0))
        self.d = ImageDraw.Draw(self.img)

    def p(self, v):
        return round(v * self.size) * SS

    def box(self, x0, y0, x1, y1, fill, r=0.0):
        self.d.rounded_rectangle([self.p(x0), self.p(y0), self.p(x1) - 1, self.p(y1) - 1], radius=r * self.size * SS, fill=fill)

    def poly(self, pts, fill):
        self.d.polygon([(x * self.size * SS, y * self.size * SS) for x, y in pts], fill=fill)


def tile(size, c1, c2):
    big = size * SS
    grad = Image.new("RGBA", (big, big))
    gd = ImageDraw.Draw(grad)
    for y in range(big):
        t = y / (big - 1)
        gd.line([(0, y), (big, y)], fill=tuple(int(c1[i] * (1 - t) + c2[i] * t) for i in range(3)) + (255,))
    mask = Image.new("L", (big, big), 0)
    m = 0.04 if size <= 24 else 0.06
    ImageDraw.Draw(mask).rounded_rectangle([big * m, big * m, big * (1 - m), big * (1 - m)], radius=big * 0.2, fill=255)
    out = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    out.paste(grad, (0, 0), mask)
    return out


def sparkle(c, cx, cy, r, fill, waist=0.24):
    w = r * waist
    c.poly([(cx, cy - r), (cx + w, cy - w), (cx + r, cy), (cx + w, cy + w),
            (cx, cy + r), (cx - w, cy + w), (cx - r, cy), (cx - w, cy - w)], fill)


def page(c, colour):
    """White sheet with a folded corner."""
    x0, y0, x1, y1, f = 0.24, 0.17, 0.76, 0.83, 0.17
    c.poly([(x0, y0), (x1 - f, y0), (x1, y0 + f), (x1, y1), (x0, y1)], WHITE)
    c.poly([(x1 - f, y0), (x1, y0 + f), (x1 - f, y0 + f)], colour + (110,))


def app_glyph(c, colour):
    """A desk with a spark on it."""
    small = c.size <= 24
    sparkle(c, 0.45 if not small else 0.5, 0.40, 0.25 if not small else 0.28, WHITE, 0.24 if not small else 0.32)
    if not small:
        sparkle(c, 0.71, 0.26, 0.10, WHITE)
    c.box(0.18, 0.67, 0.82, 0.76, WHITE, 0.02)
    c.box(0.25, 0.76, 0.33, 0.85, WHITE)
    c.box(0.67, 0.76, 0.75, 0.85, WHITE)


def writer_glyph(c, colour):
    page(c, colour)
    ink = colour + (255,)
    if c.size <= 24:
        for y, x1 in ((0.37, 0.66), (0.51, 0.66), (0.65, 0.56)):
            c.box(0.33, y, x1, y + 0.07, ink)
    else:
        c.box(0.32, 0.30, 0.52, 0.38, ink)
        for y, x1 in ((0.45, 0.68), (0.55, 0.68), (0.65, 0.68), (0.73, 0.54)):
            c.box(0.32, y, x1, y + 0.045, ink)


def sheet_glyph(c, colour):
    c.box(0.18, 0.22, 0.82, 0.78, WHITE, 0.05)
    ink = colour + (255,)
    t = 1 / c.size if c.size <= 32 else 0.035
    for y in ((0.40, 0.59) if c.size > 20 else (0.50,)):
        c.box(0.22, y, 0.78, y + t, ink)
    for x in ((0.39, 0.59) if c.size > 20 else (0.45,)):
        c.box(x, 0.40 if c.size > 20 else 0.50, x + t, 0.74, ink)
    c.box(0.22, 0.26, 0.78, 0.36 if c.size > 24 else 0.38, colour + (120,))


def slides_glyph(c, colour):
    c.box(0.15, 0.17, 0.85, 0.25, WHITE, 0.02)
    c.box(0.20, 0.25, 0.80, 0.65, WHITE)
    c.box(0.46, 0.65, 0.54, 0.76, WHITE)
    c.poly([(0.46, 0.72), (0.54, 0.72), (0.70, 0.85), (0.60, 0.85), (0.50, 0.77), (0.40, 0.85), (0.30, 0.85)], WHITE)
    c.poly([(0.42, 0.33), (0.63, 0.45), (0.42, 0.57)], colour + (255,))


def pdf_glyph(c, colour):
    page(c, colour)
    if c.size < 40:
        c.box(0.16, 0.50, 0.84, 0.68, FOLD[:3] + (255,))
        c.box(0.20, 0.53, 0.80, 0.65, colour + (255,))
        return
    c.box(0.13, 0.46, 0.87, 0.72, WHITE, 0.04)
    c.box(0.155, 0.485, 0.845, 0.695, colour + (255,), 0.02)
    font_path = os.path.join(os.environ.get("WINDIR", r"C:\Windows"), "Fonts", "segoeuib.ttf")
    big = c.size * SS
    f = ImageFont.truetype(font_path, int(big * 0.19))
    c.d.text((big * 0.5, big * 0.59), "PDF", font=f, fill=WHITE, anchor="mm")


ICONS = [
    ("app.ico", app_glyph, (52, 84, 209), (113, 72, 214)),
    ("writer.ico", writer_glyph, (43, 87, 154), (65, 120, 200)),
    ("sheet.ico", sheet_glyph, (33, 115, 70), (52, 160, 95)),
    ("slides.ico", slides_glyph, (196, 75, 37), (232, 120, 60)),
    ("pdf.ico", pdf_glyph, (200, 30, 40), (235, 70, 70)),
]


def make(glyph, c1, c2, size):
    mid = tuple((a + b) // 2 for a, b in zip(c1, c2))
    c = Canvas(size)
    glyph(c, mid)
    img = tile(size, c1, c2)
    img.alpha_composite(c.img)
    return img.resize((size, size), Image.LANCZOS)


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, glyph, c1, c2 in ICONS:
        images = [make(glyph, c1, c2, s) for s in SIZES]
        images[-1].save(os.path.join(OUT, name), sizes=[(s, s) for s in SIZES], append_images=images[:-1])
        print("wrote", name)


if __name__ == "__main__":
    main()
