#!/usr/bin/env python3
# Rebuilds the ground sample's paint (docs/sample-game.md, "The hills"), over what hills.terrain.yaml lays by
# slope and what grows by itself: a grey PNG a cluster for each material and kind of plant with any painted there,
# two texels a metre, white where it is whole, the same bytes every run. Run from the repository's root:
#
#   python3 scripts/make-ground-paint.py
from pathlib import Path

import numpy as np
from PIL import Image

OUT = Path("source/samples/ground/assets/terrain/hills")
HALF = 256  # the ground's, and a cluster's side, in metres
TEXELS = 2  # a metre

# The paint of a plant that grows by itself where that is left as it is (source/tools/cook/Plants.cpp).
AS_IT_GROWS = 128 / 255

z, x = (np.mgrid[0 : 2 * HALF * TEXELS, 0 : 2 * HALF * TEXELS] + 0.5) / TEXELS - HALF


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


def within(distance, fade):
    """1 up to a line, 0 from fade metres past it."""
    return np.clip(1 - distance / fade, 0, 1)


def to_track(points):
    """How far the middle of the nearest of the lines between the points is, in metres."""
    nearest = np.full(x.shape, np.inf)
    for (ax, az), (bx, bz) in zip(points, points[1:]):
        along = np.clip(((x - ax) * (bx - ax) + (z - az) * (bz - az)) / ((bx - ax) ** 2 + (bz - az) ** 2), 0, 1)
        nearest = np.minimum(nearest, np.hypot(x - ax - along * (bx - ax), z - az - along * (bz - az)))
    return nearest


ragged = noise(6, 21) + 0.5 * noise(2.5, 22) + 0.3 * noise(1.2, 23)

# The proving ground's grid, inside the ground that is level (make-ground-heights.py), worn at its edge.
past = np.hypot(np.maximum(np.maximum(-73 - x, x - 105), 0), np.maximum(np.maximum(-117 - z, z - 35), 0))
proving = within(past + 1.2 * ragged - 1, 2.5)

# The track, from the walker's way behind the start, round the lander's pad, to the top of the hill.
way = np.linspace(0, 1, 65)
turn = np.clip((way - 0.12) / 0.5, 0, 1)
track = to_track(
    list(zip(8 - 149 * way, 23.5 - 11.5 * turn**2 * (3 - 2 * turn) + 2.5 * np.sin(4 * np.pi * way) * way))
)
gravel = within(track + 0.5 * ragged - 1.8, 1.2)

# Bare earth beside the grid, in places beside the track, and in patches where the grass is thin.
bare = np.maximum(within(track + 1.2 * ragged + 3 * noise(14, 25) - 2, 2), within(past + 2 * ragged - 4, 4))
patches = np.clip(1.6 * (0.8 * noise(23, 24) + 0.5 * noise(70, 26) + 0.35 * ragged) - 0.6, 0, 0.9)

# Ferns in hollows of the grass, and poppies thick beside the road past the bridge.
ferns = np.clip(2.2 * (0.7 * noise(29, 31) + 0.5 * noise(7, 32)) - 0.9, 0, 1) * (1 - np.maximum(bare, patches))
poppies = AS_IT_GROWS + (1 - AS_IT_GROWS) * within(np.hypot(x - 14, z - 82) + 5 * ragged - 9, 6)

# Reeds along the lake's west and south shore, with a gap to see over it by, and a few on its south-east, as far as its
# water lets them.
marsh = np.minimum(np.hypot(x - 29, z - 103) - 9, np.hypot(x - 44, z - 121) - 7)
marsh = np.minimum(marsh, np.minimum(np.hypot(x - 63, z - 120) - 2, np.hypot(x - 72, z - 111) - 3))
reeds = within(marsh + 3 * ragged - 2, 3)

for name, paint, unpainted in [
    ("dirt", np.maximum(bare, patches), 0),
    ("ground-proving", proving, 0),
    ("gravel", gravel, 0),
    ("plants/fern", ferns, 0),
    ("plants/poppy", poppies, AS_IT_GROWS),
    ("plants/reed", reeds, 0),
]:
    texels = np.round(paint * 255).astype(np.uint8)
    (OUT / name).mkdir(parents=True, exist_ok=True)
    side = HALF * TEXELS
    for row in (-1, 0):
        for column in (-1, 0):
            file = OUT / name / f"r{row}-c{column}.png"
            cluster = texels[(row + 1) * side : (row + 2) * side, (column + 1) * side : (column + 2) * side]
            if (cluster != round(unpainted * 255)).any():
                Image.fromarray(cluster).save(file, optimize=True)
            else:
                file.unlink(missing_ok=True)
