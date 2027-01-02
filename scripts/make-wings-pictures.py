#!/usr/bin/env python3
"""Draws the pictures of the test mod with wings (source/test/mods/wings), shapes of our own.

A wing's are in light greys on nothing, so that a stylesheet gives them their colour and what fills them goes by
their alpha; the gaps between the feathers are of nothing too. Of an ability's two, the leaf has an alpha channel and
the hill has none. Those two are the test content's also (source/test/content/ui), for its round buttons.

    python3 scripts/make-wings-pictures.py
"""

import pathlib

import numpy as np
from PIL import Image, ImageDraw

TESTS = pathlib.Path(__file__).resolve().parent.parent / "source/test"
MOD = TESTS / "mods/wings/ui/wings"
# A picture's own pixels are two to one of the display's, for a screen of 1440 lines and more; each is drawn finer.
SCALE = 2
FINER = 8


def curve(points, along):
    """A Bezier curve's points at each of along, 0 to 1."""
    points = [np.outer(np.ones_like(along), point) for point in points]
    while len(points) > 1:
        points = [a * (1 - along)[:, None] + b * along[:, None] for a, b in zip(points, points[1:])]
    return points[0]


def sideways(line):
    """Across a line at each of its points, one long."""
    way = np.gradient(line, axis=0)
    way /= np.hypot(way[:, 0], way[:, 1])[:, None]
    return np.stack([-way[:, 1], way[:, 0]], 1)


def band(line, left, right):
    """What lies within so much of a line to either side of it."""
    across = sideways(line)
    return np.concatenate([line + across * left[:, None], (line - across * right[:, None])[::-1]])


class Sheet:
    def __init__(self, width, height):
        self.size = (width * SCALE, height * SCALE)
        fine = tuple(side * FINER for side in self.size)
        self.alpha, self.shade = Image.new("L", fine, 0), Image.new("L", fine, 255)

    def fill(self, shape, shade):
        """In a shade of grey, or with none rubbed out."""
        shape = [tuple(point * SCALE * FINER) for point in shape]
        ImageDraw.Draw(self.alpha).polygon(shape, fill=0 if shade is None else 255)
        if shade is not None:
            ImageDraw.Draw(self.shade).polygon(shape, fill=min(shade, 255))

    def save(self, *paths):
        width, height = self.size
        alpha, shade = (np.asarray(each, float) / 255 for each in (self.alpha, self.shade))
        mean = lambda fine: fine.reshape(height, FINER, width, FINER).mean((1, 3))
        solid = mean(alpha)
        grey = np.where(solid > 0, mean(alpha * shade) / np.maximum(solid, 1e-6), 1)
        picture = np.round(np.dstack([grey, grey, grey, solid]) * 255).astype("uint8")
        for path in paths:
            Image.fromarray(picture, "RGBA").save(path, optimize=True)


def feather(sheet, root, tip, wide, shade):
    """Bent a little, broad from its root to near its tip, darker under its quill, with a gap rubbed out round it."""
    gap, bend, above, below = 1.1, 0.1, 0.42, 0.58
    along = np.linspace(0, 1, 90)
    reach = tip - root
    line = curve([root, (root + tip) / 2 + bend * np.array([-reach[1], reach[0]]), tip], along)
    width = wide * (0.5 + 0.5 * np.sin(np.clip(along / 0.55, 0, 1) * np.pi / 2)) * np.clip(1 - along**3.2, 0, 1) ** 0.62
    sheet.fill(band(line, width * above + gap, width * below + gap), None)
    sheet.fill(band(line, width * above, width * below), shade)
    sheet.fill(band(line, 0 * width, width * below), shade - 26)
    quill = np.clip(0.9 * (1 - along), 0.12, 1)
    sheet.fill(band(line, quill, quill), shade + 14)


def wing(name, size, arm, tips, wide, thick):
    """Feathers from along an arm to their tips, two shorter rows over the roots of the first, and the arm over all."""
    sheet = Sheet(*size)
    tips = np.array(tips, float)
    for reach, shade, width, count in (
        (1, 226, wide, len(tips)),
        (0.56, 240, wide * 0.92, len(tips) + 1),
        (0.33, 250, wide * 0.8, len(tips) + 1),
    ):
        for place in np.linspace(0, 1, count):
            at = place * (len(tips) - 1)
            tip = np.array([np.interp(at, range(len(tips)), tips[:, axis]) for axis in (0, 1)])
            root = curve(arm, np.array([0.06 + 0.9 * place]))[0]
            root = root + (tip - root) * 0.05
            feather(sheet, root, root + (tip - root) * reach, width, shade)
    along = np.linspace(0, 1, 160)
    half = (thick[0] + (thick[1] - thick[0]) * along) * np.clip(1 - (2 * np.abs(along - 0.5)) ** 9, 0, 1) ** 0.5
    line = curve(arm, along)
    sheet.fill(band(line, half + 1.1, half + 1.1), None)
    sheet.fill(band(line, half, half), 255)
    sheet.save(MOD / name)


def leaf(*paths):
    sheet = Sheet(64, 64)
    along = np.linspace(0, 1, 120)
    edges = [[(10, 55), (3, 14), (32, 6), (56, 6)], [(56, 6), (59, 33), (49, 63), (10, 55)]]
    sheet.fill(np.concatenate([curve(edge, along) for edge in edges]), 255)
    vein = 1.7 * (1 - along) + 0.3
    sheet.fill(band(curve([(6, 59), (26, 36), (50, 14)], along), vein, vein), None)
    sheet.save(*paths)


def hill(*paths):
    """Under a sun with rays, whole to its corners."""
    side = 128
    y, x = np.mgrid[0 : side * 4, 0 : side * 4] / (side * 4)
    picture = np.stack([0.63 + 0.35 * y, 0.55 + 0.25 * y, 0.75 - 0.4 * y], -1)
    rays = np.sin(np.arctan2(y - 0.42, x - 0.62) * 16) > 0
    picture[~rays] = np.clip(picture[~rays] * 1.12, 0, 1)
    picture[np.hypot(x - 0.62, y - 0.42) < 0.17] = (1, 0.95, 0.72)
    picture[y > 0.7 + 0.1 * np.sin(x * 5 + 0.6)] = (0.25, 0.42, 0.42)
    picture[y > 0.84 - 0.11 * np.sin(x * 4 + 2.6)] = (0.13, 0.24, 0.3)
    picture = picture.reshape(side, 4, side, 4, 3).mean((1, 3))
    for path in paths:
        Image.fromarray(np.round(picture * 255).astype("uint8"), "RGB").save(path, optimize=True)


wing("upper.png", (200, 240), [(158, 232), (207, 182), (202, 100), (136, 34)],
     [(40, 222), (12, 196), (1, 162), (2, 124), (13, 88), (32, 54), (58, 26), (92, 5)], 29, (6.5, 3.0))
wing("lower.png", (160, 140), [(152, 92), (166, 40), (128, 4), (70, 8)],
     [(116, 137), (84, 130), (54, 114), (28, 90), (8, 60), (4, 28)], 23, (5.5, 2.6))
leaf(MOD / "leaf.png", TESTS / "content/ui/leaf.png")
hill(MOD / "hill.png", TESTS / "content/ui/hill.png")
