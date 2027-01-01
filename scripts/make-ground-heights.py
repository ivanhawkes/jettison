#!/usr/bin/env python3
# Rebuilds the ground sample's heights (docs/sample-game.md, "The hills"): 512 m square at a sample a
# metre, a 16-bit PNG a cluster, the same bytes every run. Run from the repository's root:
#
#   python3 scripts/make-ground-heights.py
#
# The heights' range is hills.terrain.yaml's: a step of a millimetre, so level ground is 0 to the bit.
from pathlib import Path

import numpy as np
from PIL import Image

OUT = Path("source/samples/ground/assets/terrain/hills")
LOWEST = -16.0
STEP = 0.001
SQUARES = 256  # a cluster's side, one tile
HALF = 256  # the ground's

z, x = np.mgrid[-HALF : HALF + 1, -HALF : HALF + 1].astype(np.float64)


def ease(t):
    """0 to 1 over t's 0 to 1, straight but for its ends, so its steepest is 1.25 times its mean."""
    t = np.clip(t, 0, 1)
    r = 0.2
    k = 1 / (1 - r)
    return np.where(t < r, k * t * t / (2 * r), np.where(t > 1 - r, 1 - k * (1 - t) ** 2 / (2 * r), k * (t - r / 2)))


def outside(x0, x1, z0, z1, fade):
    """0 within a rectangle, 1 from fade metres outside it."""
    dx = np.maximum(np.maximum(x0 - x, x - x1), 0)
    dz = np.maximum(np.maximum(z0 - z, z - z1), 0)
    return ease(np.hypot(dx, dz) / fade)


def mound(cx, cz, east, west, north, south):
    """1 at its middle, 0 at its foot, each side its own length."""
    dx = (x - cx) / np.where(x > cx, east, west)
    dz = (z - cz) / np.where(z > cz, south, north)
    return ease(1 - np.hypot(dx, dz))


def noise(size, seed):
    """Smooth noise from -1 to 1, a value every size metres."""
    n = int(2 * HALF / size) + 3
    values = np.random.Generator(np.random.PCG64(seed)).uniform(-1, 1, (n, n))
    u, v = (x + HALF) / size, (z + HALF) / size
    i, j = u.astype(int), v.astype(int)
    a, b = u - i, v - j
    a, b = a * a * (3 - 2 * a), b * b * (3 - 2 * b)
    top = values[j, i] * (1 - a) + values[j, i + 1] * a
    low = values[j + 1, i] * (1 - a) + values[j + 1, i + 1] * a
    return top * (1 - b) + low * b


# Nowhere dead flat, but where it is levelled below.
h = 0.4 * noise(40, 1)
# Rolling ground, over the line two clusters meet on.
h += 1.4 * np.sin(x * 2 * np.pi / 46) * np.sin(z * 2 * np.pi / 38 + 0.5) * mound(-32, 128, 70, 70, 60, 60) * 1.4
# The rough stretch.
h += 0.16 * (noise(3, 2) + 0.5 * noise(1.5, 3)) * ease(2 * mound(156, 10, 40, 40, 55, 55))

# The proving ground and the straight beside its posts are level, and so is the ground about each of
# its blocks (src/Course.cpp).
h *= outside(-78, 110, -122, 40, 24)
# A bank to cross, either side of the straight, 17 degrees each way.
h += 2.0 * ease(1 - np.abs(z + 136) / 8) * ease((110 - np.abs(x)) / 20)
h *= outside(-16, 18, -192, 0, 14)
for bx, bz in [(-60, -185), (55, -190), (185, -80), (-180, -70), (-150, 175), (150, 185)]:
    h *= outside(bx - 16, bx + 16, bz - 10, bz + 10, 14)

# The hill: a run-up of 11 to 14 degrees from the start's side, and 28 at its back.
h += 12.0 * mound(-141, 12, 62, 28, 48, 48)
# The dip, 14 degrees all round.
h -= 8.0 * mound(52, 98, 40, 40, 40, 40)

# Shoals to bathe from, 7.5 degrees down into the lake, off its shore's place and by the way out to its middle
# (make-ground-paint.py lays their sand): their sides go down to its bed over so many metres, and so do their ends.
for cx, cz, half in [(40.5, 76.9, 4.0), (36.0, 115.6, 3.0)]:
    ox, oz = np.array([52 - cx, 98 - cz]) / np.hypot(52 - cx, 98 - cz)
    out, across = (x - cx) * ox + (z - cz) * oz, np.abs((z - cz) * ox - (x - cx) * oz)
    sand = -3.0 - 0.13 * out
    h += np.maximum(sand - h, 0) * ease((half + 5 - across) / 5) * ease((23 - out) / 14) * (out > -6)

# The sludge pool's dip, off the swells the tests drive over, in ground laid lower round it, its banks uneven.
away = np.hypot(x + 62, z - 158)
h *= 1 - 0.8 * ease((22 - away) / 6)
h -= 2.3 * ease((17.5 - away - 2.2 * noise(8, 5) - 0.6 * noise(3, 6)) / 11)

# The edge of the world rises into hills of uneven height, to steeper than a wheel grips, round its corners with no
# crease.
east, south = (np.maximum(np.abs(way) - 200, 0) / (HALF - 200) for way in (x, z))
h += (25.0 + 9.0 * noise(45, 4)) * (1 - (1 - east**2) * (1 - south**2))

samples = np.round((h - LOWEST) / STEP)
assert samples.min() >= 0 and samples.max() <= 65535
samples = samples.astype(np.uint16)
OUT.mkdir(parents=True, exist_ok=True)
for row in (-1, 0):
    for column in (-1, 0):
        r, c = row * SQUARES + HALF, column * SQUARES + HALF
        cluster = samples[r : r + SQUARES + 1, c : c + SQUARES + 1]
        Image.fromarray(cluster).save(OUT / f"r{row}-c{column}.png", optimize=True)
