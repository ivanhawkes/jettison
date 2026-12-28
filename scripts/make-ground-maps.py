#!/usr/bin/env python3
# Rebuilds the maps laid over the ground sample's hills (docs/terrain.md, "Maps laid over it"): a colour and a
# normal map of 4096 texels a side for all of it, 8 to a metre, the same bytes every run. Dry grass on what stands
# high, damp in the hollows, bands in the rock, and gullies down the steep sides, of which the heights know nothing.
# The proving ground has none. Made from the heights (make-ground-heights.py). Run from the repository's root:
#
#   python3 scripts/make-ground-maps.py
from pathlib import Path

import numpy as np
from PIL import Image

HILLS = Path("source/samples/ground/assets/terrain/hills")
LOWEST = -16.0  # make-ground-heights.py's
STEP = 0.001
HALF = 256  # the ground's, and a cluster's side, in metres
SIDE = 4096
METRE = SIDE // (2 * HALF)

at = ((np.arange(SIDE) + 0.5) / METRE - HALF).astype(np.float32)
x, z = np.meshgrid(at, at)


def between(values, size, first):
    """A grid of values, one every size metres from first on, at each texel."""
    place = (at - first) / size
    i = np.clip(place.astype(int), 0, len(values) - 2)
    t = (place - i).astype(np.float32)
    down = values[i] * (1 - t)[:, None] + values[i + 1] * t[:, None]
    return down[:, i] * (1 - t) + down[:, i + 1] * t


def noise(size, seed):
    """Smooth noise from -1 to 1, a value every size metres."""
    n = int(2 * HALF / size) + 3
    values = np.random.Generator(np.random.PCG64(seed)).uniform(-1, 1, (n, n)).astype(np.float32)
    place = (at + HALF) / size
    i = place.astype(int)
    t = (place - i).astype(np.float32)
    t = t * t * (3 - 2 * t)
    down = values[i] * (1 - t)[:, None] + values[i + 1] * t[:, None]
    return down[:, i] * (1 - t) + down[:, i + 1] * t


def ease(t):
    t = np.clip(t, 0, 1)
    return t * t * (3 - 2 * t)


def furrows(t):
    """0 between two, down to -1 along the middle of each, one for every 1 of t."""
    return -((1 - np.abs(np.sin(np.pi * t))) ** 2)


samples = np.zeros((2 * HALF + 1, 2 * HALF + 1), np.float32)
for row in (-1, 0):
    for column in (-1, 0):
        r, c = (row + 1) * HALF, (column + 1) * HALF
        cluster = np.asarray(Image.open(HILLS / f"r{row}-c{column}.png")).astype(np.float32)
        samples[r : r + HALF + 1, c : c + HALF + 1] = cluster * STEP + LOWEST
height = between(samples, 1, -HALF)
down, across = (between(each, 1, -HALF) for each in np.gradient(samples))
slope = np.hypot(down, across)

# The proving ground and the straight beside its posts, with room round them.
free = ease(np.hypot(np.maximum(np.abs(x - 16) - 98, 0), np.maximum(np.abs(z + 46) - 80, 0)) / 20)
warp = 2.5 * noise(12, 41) + 0.8 * noise(3, 42)

# How far round the rising edge of the world a place is, down whose sides the gullies go, or round the hill.
CORNER = 40.0
quarter = 400 + CORNER * np.pi / 2
out_x, out_z = np.abs(x), np.abs(z)
turn = np.arctan2(np.maximum(out_z - 200, 0), np.maximum(out_x - 200, 0))
round_edge = np.minimum(out_z, 200) + CORNER * turn + 200 - np.minimum(out_x, 200)
round_edge = np.where(
    z > 0, np.where(x > 0, round_edge, 2 * quarter - round_edge),
    np.where(x < 0, 2 * quarter + round_edge, 4 * quarter - round_edge)
)
from_hill = np.hypot(x + 141, z - 12)
# In turns, so that whole numbers of them meet behind.
turned = np.where(from_hill < 75, np.arctan2(z - 12, x + 141) / (2 * np.pi) * 210, round_edge / (4 * quarter) * 1850)
wide, narrow = np.where(from_hill < 75, 23, 205), np.where(from_hill < 75, 57, 499)
length = np.where(from_hill < 75, 210, 1850)
gullies = 1.4 * furrows((turned + warp) / length * wide) + 0.5 * furrows((turned + warp) / length * narrow)

# Not on the bank or in the dip.
runs = np.where(from_hill < 75, 1, ease((np.maximum(out_x, out_z) - 185) / 15))
gullies *= runs

# Ledges where it is rock, by height.
rock = ease((slope - 0.42) / 0.2)
layer = (height + 0.5 * noise(30, 43)) / 2.6
relief = gullies * ease((slope - 0.14) / 0.2) + 0.22 * rock * np.sin(2 * np.pi * layer + np.sin(2 * np.pi * layer))
dz, dx = np.gradient(relief, 1 / METRE)
normal = np.stack([-(across + dx), down + dz, np.ones_like(down)], -1)
normal /= np.linalg.norm(normal, axis=-1, keepdims=True)
cover = ease((slope - 0.1) / 0.12) * runs * free

ragged = 0.7 * noise(9, 44) + 0.4 * noise(3, 45)
dry = np.clip(0.9 * noise(61, 46) + 0.5 * noise(24, 47) + 0.35 * ragged + height / 14 - 0.15, 0, 1) * 0.75
damp = ease((2.5 * ragged - 2 - height) / 6) * 0.6
bands = 0.5 + 0.5 * np.sin(2 * np.pi * layer / 1.7)
colour = np.zeros((SIDE, SIDE, 4), np.float32)
for tone, amount in [
    ((168, 142, 88), dry),
    ((58, 70, 36), damp),
    (np.stack([118 + 30 * bands, 100 + 18 * bands, 82 + 4 * bands], -1), 0.8 * rock),
    ((70, 56, 40), 0.45 * np.clip(-gullies - 0.5, 0, 1) * ease((slope - 0.2) / 0.2)),
]:
    amount = amount[..., None]
    colour[..., :3] += (np.asarray(tone, np.float32) - colour[..., :3]) * amount / np.maximum(
        amount + colour[..., 3:] * (1 - amount), 1e-6
    )
    colour[..., 3:] += (1 - colour[..., 3:]) * amount
colour[..., 3] *= free * 255

# What covers nothing says nothing, and is small.
laid = {"color": colour, "normal": np.concatenate([normal * 127 + 128, cover[..., None] * 255], -1)}
(HILLS / "over").mkdir(exist_ok=True)
for what, texels in laid.items():
    texels = np.round(np.clip(texels, 0, 255)).astype(np.uint8)
    texels[texels[..., 3] == 0] = 0
    Image.fromarray(texels).save(HILLS / "over" / f"whole-{what}.png", optimize=True)
