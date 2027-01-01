#!/usr/bin/env python3
# Rebuilds the ground sample's paint (docs/sample-game.md, "The hills"), over what hills.terrain.yaml lays by
# slope and what grows by itself: a grey PNG a cluster for each material and kind of plant with any painted there,
# two texels a metre, white where it is whole, the same bytes every run. Run from the repository's root:
#
#   python3 scripts/make-ground-paint.py
#
# And from the heights, which are made first, pictures as wide as the waters they go with: how wet the lake leaves its
# edge, and the crust and the skin of the sludge pool.
from pathlib import Path

import numpy as np
from PIL import Image

OUT = Path("source/samples/ground/assets/terrain/hills")
HALF = 256  # the ground's, and a cluster's side, in metres
TEXELS = 2  # a metre

# The paint of a plant that grows by itself where that is left as it is (source/tools/cook/Plants.cpp).
AS_IT_GROWS = 128 / 255

LOWEST = -16.0  # make-ground-heights.py's
PICTURES = Path("source/samples/ground/assets/textures/water")

# The waters as hills.terrain.yaml has them: their middles, across, and how high they lie.
LAKE = (52, 98, 60, -3.0)
POOL = (-62, 158, 30, -1.3)

z, x = (np.mgrid[0 : 2 * HALF * TEXELS, 0 : 2 * HALF * TEXELS] + 0.5) / TEXELS - HALF


def noise(size, seed, at=None):
    """Smooth noise from -1 to 1, a value every size metres, at every texel of the ground's or at x and z."""
    n = int(2 * HALF / size) + 3
    values = np.random.Generator(np.random.PCG64(seed)).uniform(-1, 1, (n, n))
    u, v = ((along + HALF) / size for along in at or (x, z))
    i, j = u.astype(int), v.astype(int)
    a, b = u - i, v - j
    a, b = a * a * (3 - 2 * a), b * b * (3 - 2 * b)
    top = values[j, i] * (1 - a) + values[j, i + 1] * a
    low = values[j + 1, i] * (1 - a) + values[j + 1, i + 1] * a
    return top * (1 - b) + low * b


def within(distance, fade):
    """1 up to a line, 0 from fade metres past it."""
    return np.clip(1 - distance / fade, 0, 1)


def heights(px, pz):
    """The ground's, between its samples, in metres."""
    u, v = np.clip(px + HALF, 0, 2 * HALF - 1e-6), np.clip(pz + HALF, 0, 2 * HALF - 1e-6)
    i, j = u.astype(int), v.astype(int)
    a, b = u - i, v - j
    top = samples[j, i] * (1 - a) + samples[j, i + 1] * a
    return LOWEST + 0.001 * (top * (1 - b) + (samples[j + 1, i] * (1 - a) + samples[j + 1, i + 1] * a) * b)


def over(water, texels):
    """The places of a picture's texels, laid from above over a water."""
    middle_x, middle_z, side, _ = water
    down, along = (np.mgrid[0:texels, 0:texels] + 0.5) / texels * side - side / 2
    return middle_x + along, middle_z + down


def painted(paint, px, pz):
    """What is painted at places, by the nearest texel."""
    return paint[((pz + HALF) * TEXELS).astype(int), ((px + HALF) * TEXELS).astype(int)]


def save(name, word, picture):
    """A map, by its word."""
    (PICTURES / name).mkdir(parents=True, exist_ok=True)
    texels = np.round(np.clip(picture, 0, 1) * 255).astype(np.uint8)
    Image.fromarray(texels).save(PICTURES / name / f"{name}-{word}.png", optimize=True)


def save_colour(name, colour, alpha=None):
    """From linear."""
    encoded = np.where(colour <= 0.0031308, colour * 12.92, 1.055 * np.maximum(colour, 1e-9) ** (1 / 2.4) - 0.055)
    save(name, "color", encoded if alpha is None else np.dstack([encoded, alpha]))


samples = np.zeros((2 * HALF + 1, 2 * HALF + 1))
for row in (-1, 0):
    for column in (-1, 0):
        r, c = (row + 1) * HALF, (column + 1) * HALF
        samples[r : r + HALF + 1, c : c + HALF + 1] = np.asarray(Image.open(OUT / f"r{row}-c{column}.png"))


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
# But not round the sludge pool, whose own dead earth it would lie over.
patches *= np.clip((np.hypot(x - POOL[0], z - POOL[1]) - 22) / 8, 0, 1)

# Sand on the lake's shoals (make-ground-heights.py), from where the grass thins out to as far as one would wade; and how
# far from them.
ground = heights(x, z)
sand, aside = np.zeros(x.shape), np.full(x.shape, np.inf)
for cx, cz, half in [(40.5, 76.9, 4.0), (36.0, 115.6, 3.0)]:
    ox, oz = np.array([LAKE[0] - cx, LAKE[1] - cz]) / np.hypot(LAKE[0] - cx, LAKE[1] - cz)
    out, across = (x - cx) * ox + (z - cz) * oz, np.abs((z - cz) * ox - (x - cx) * oz)
    # Spread as it goes down.
    wide = half + 0.3 * np.maximum(out, 0) + 2 * noise(5, 33)
    strip = within(across + 1.1 * ragged - wide, 2.5) * within(1.5 * ragged - 3.5 - out, 3)
    sand = np.maximum(sand, strip * within(LAKE[3] - 1.5 + 0.35 * ragged - ground, 1) * (out < 20))
    aside = np.minimum(aside, np.hypot(np.maximum(across - half, 0), np.maximum(np.maximum(-3 - out, out - 12), 0)))

# Ferns in hollows of the grass, and poppies thick beside the road past the bridge.
ferns = np.clip(2.2 * (0.7 * noise(29, 31) + 0.5 * noise(7, 32)) - 0.9, 0, 1) * (1 - np.maximum(bare, patches))
ferns *= 1 - sand
poppies = AS_IT_GROWS + (1 - AS_IT_GROWS) * within(np.hypot(x - 14, z - 82) + 5 * ragged - 9, 6)

# Reeds along the lake's west and south shore, with a gap to see over it by, a few on its south-east and across it on
# its north-east, as far as its water lets them, thinning out towards the sand.
marsh = np.minimum(np.hypot(x - 29, z - 103) - 9, np.hypot(x - 44, z - 121) - 7)
marsh = np.minimum(marsh, np.minimum(np.hypot(x - 63, z - 120) - 2, np.hypot(x - 72, z - 111) - 3))
marsh = np.minimum(marsh, np.minimum(np.hypot(x - 68, z - 83) - 4, np.hypot(x - 56, z - 74) - 3))
reeds = within(marsh + 3 * ragged - 2, 3) * np.clip((aside + 0.7 * ragged - 1) / 5, 0, 1)

for name, paint, unpainted in [
    ("dirt", np.maximum(bare, patches), 0),
    ("ground-proving", proving, 0),
    ("gravel", gravel, 0),
    ("sand", sand, 0),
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

# How wet the lake leaves the ground at its edge: as far up as it soaks, so wide on flat ground and narrow on steep, and
# further in one place than the next; less on turf than on bare ground. As wet under it, so that it has no inner line.
at = over(LAKE, 512)
up = heights(*at) - LAKE[3]
soaks = 0.28 + 0.34 * noise(7, 41, at) + 0.12 * noise(1.7, 42, at)
wet = np.where(up > 0, np.clip(1 - up / np.maximum(soaks, 0.04), 0, 1) ** 1.5, np.clip(1 + (up + 0.6) / 1.6, 0, 1))
wet *= 0.3 + 0.35 * painted(np.maximum(np.maximum(bare, patches), sand), *at) + 0.08 * noise(0.8, 43, at)
save_colour("lake-edge", np.full((*wet.shape, 3), np.array([0.030, 0.025, 0.018])), wet)

# The pool's crust, a stain left round it as it sank, over its edge and out onto it in rags: pale and yellow at the top,
# brown by the sludge.
at = over(POOL, 1024)
up = heights(*at) - POOL[3]
rough = noise(4, 51, at) + 0.6 * noise(1.3, 52, at) + 0.4 * noise(0.4, 53, at) + 0.25 * noise(0.13, 54, at)
top = 0.34 + 0.13 * rough
crust = np.where(up > 0, np.clip((top - up) / 0.12, 0, 1), np.clip(1 + (up + 0.10 + 0.10 * rough) / 0.10, 0, 1))
crust *= np.clip(0.75 + 0.35 * noise(0.5, 55, at) + 0.3 * noise(0.17, 56, at), 0, 1)
pale = np.clip(up / np.maximum(top, 0.05) + 0.35 * noise(0.3, 57, at), 0, 1)[..., None]
save_colour("pool-crust", np.array([0.050, 0.036, 0.016]) * (1 - pale) + np.array([0.23, 0.18, 0.075]) * pale, 0.92 * crust)

# Its skin: thick muck of two colours drawn out into each other, and scum in patches with froth at their rims. The
# colour, and how rough it is.
at = over(POOL, 2048)
bent = [along + 1.6 * noise(5, 61 + index, at) + 0.5 * noise(1.5, 63 + index, at) for index, along in enumerate(at)]
muck = np.clip(0.5 + 0.9 * noise(3, 65, bent) + 0.4 * noise(0.9, 66, bent), 0, 1)[..., None]
colour = np.array([0.032, 0.025, 0.010]) * (1 - muck) + np.array([0.088, 0.082, 0.016]) * muck
patch = 0.8 * noise(4.5, 67, bent) + 0.5 * noise(1.2, 68, at) + 0.3 * noise(0.35, 69, at) + 0.2 * noise(0.1, 70, at)
scum = np.clip((patch - 0.35) / 0.12, 0, 1)[..., None]
froth = np.exp(-(((patch - 0.38) / 0.07) ** 2))[..., None] * np.clip(0.5 + noise(0.07, 71, at), 0, 1)[..., None]
dull = np.array([0.125, 0.105, 0.045]) * (1 + 0.35 * noise(0.25, 72, at))[..., None]
colour = colour * (1 - 0.85 * scum) + dull * 0.85 * scum
colour = colour * (1 - 0.6 * froth) + np.array([0.24, 0.21, 0.12]) * 0.6 * froth
save_colour("pool-sludge", colour)
skin = np.clip(0.58 + 0.3 * scum + 0.1 * froth + 0.06 * noise(0.6, 73, at)[..., None], 0, 1)[::2, ::2]
save("pool-sludge", "orm", np.dstack([np.ones(skin.shape), skin, np.zeros(skin.shape)]))
