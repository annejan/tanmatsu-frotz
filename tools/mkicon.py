#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Draws the app icons (metadata/icon16.png, icon32.png, icon64.png): a
# text prompt, ">" and a cursor block, on a dark screen. Each size is drawn
# on its own grid, so the small ones stay sharp.
#   tools/mkicon.py

import os
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "metadata")

SCREEN = (24, 28, 24, 255)
EDGE = (90, 100, 90, 255)
TEXT = (232, 224, 160, 255)


def draw(size):
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    u = size / 16.0  # one unit of a 16 x 16 grid
    radius = max(1, round(2 * u))
    d.rounded_rectangle([0, 0, size - 1, size - 1], radius=radius, fill=SCREEN, outline=EDGE,
                        width=max(1, round(u / 2)))
    w = max(1, round(1.5 * u))
    # The prompt: ">" from (3, 5) to (7, 8) to (3, 11).
    pts = [(3 * u, 5 * u), (7 * u, 8 * u), (3 * u, 11 * u)]
    d.line(pts, fill=TEXT, width=w, joint="curve")
    # The cursor: a block from (9, 9) to (13, 11).
    d.rectangle([round(9 * u), round(9 * u), round(13 * u) - 1, round(11 * u) - 1], fill=TEXT)
    return img


for size in (16, 32, 64):
    draw(size).save(os.path.join(OUT, "icon%d.png" % size))
    print("metadata/icon%d.png" % size)
