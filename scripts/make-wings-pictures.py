#!/usr/bin/env python3
"""Draws the pictures of the test mod with wings (source/test/mods/wings), plain shapes of our own.

A wing's are white on nothing, with gaps, so that a stylesheet gives them their colour and what fills them goes by
their alpha.

    python3 scripts/make-wings-pictures.py
"""

import math
import pathlib

from PIL import Image, ImageDraw

OUT = pathlib.Path(__file__).resolve().parent.parent / "source/test/mods/wings/ui/wings"
FINER = 4


def feather(root, turn, near, far, wide):
    """A blade from near to far of its root, at an angle in degrees anticlockwise from the right, bent downward."""
    edges = ([], [])
    for step in range(25):
        along = step / 24
        reach = near + (far - near) * along
        bent = math.radians(turn + 14 * along * along)
        across = wide * math.sin(math.pi * along ** 0.6) / 2
        for edge, side in zip(edges, (1, -1)):
            edge.append((root[0] + reach * math.cos(bent) + side * across * math.sin(bent),
                         root[1] - reach * math.sin(bent) + side * across * math.cos(bent)))
    return edges[0] + edges[1][::-1]


def draw(name, width, height, blades):
    picture = Image.new("L", (width * FINER, height * FINER), 0)
    pen = ImageDraw.Draw(picture)
    for blade in blades:
        pen.polygon([(x * FINER, y * FINER) for x, y in blade], fill=255)
    alpha = picture.resize((width, height), Image.LANCZOS)
    white = Image.new("L", (width, height), 255)
    Image.merge("RGBA", (white, white, white, alpha)).save(OUT / name, optimize=True)


# The roots are past the edge that each fills from, so that a little is seen as soon as there is any.
draw("upper.png", 200, 240, [feather((196, 256), 102 + 11 * n, 46, 244 - 9 * n, 25) for n in range(6)])
draw("lower.png", 160, 140, [feather((200, 4), 184 + 12 * n, 46, 196 - 14 * n, 21) for n in range(4)])

# An ability's, which goes dark or blue by its image-color: light shapes on a grey that is not black.
icon = Image.new("RGB", (64 * FINER, 64 * FINER), (150, 150, 165))
pen = ImageDraw.Draw(icon)
pen.polygon([(x * FINER, y * FINER) for x, y in ((32, 8), (52, 48), (32, 38), (12, 48))], fill=(240, 240, 245))
icon.resize((64, 64), Image.LANCZOS).save(OUT / "ability.png", optimize=True)
