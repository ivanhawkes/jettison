#!/usr/bin/env python3
# Makes a small ground of several biomes to look at and to time (docs/terrain.md, "Biomes"), in the build tree and never
# committed: the ground sample's content with its hills replaced by 512 m of low swells, on one tile of which a meadow,
# a ferny heath and a dry steppe meet, with a marsh round the lake by the water's rule: some twenty kinds of plant and a
# pebble. The same bytes every run. The build makes it with its biomes on, for the reference views of a border
# (source/test/frames/views.txt). By hand, from the repository's root and with the tree's ground sample built:
#
#   python3 source/samples/ground/make_biome_ground.py [--build-dir build/clang-release] [--biomes on|off] [--few]
#
# With --biomes off it is the same ground with the terrain's own plants alone, as every terrain was before biomes: for
# a picture of before. --few has four kinds a biome and twelve in all. Then
# <build dir>/source/samples/ground/ground --content build/biome-ground/content, and the console's sequences
# biome-eye, biome-along and biome-high stand still at the border, biome-down looks straight down on where the three
# meet, and biome-pan goes slowly across.
import argparse
import json
import shutil
import struct
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image

parser = argparse.ArgumentParser()
parser.add_argument("--build-dir", type=Path, default=Path("build/clang-release"))
parser.add_argument("--biomes", choices=("on", "off"), default="on")
parser.add_argument("--few", action="store_true")
parser.add_argument("--border", type=float, default=24, help="metres two biomes are mixed over")
parser.add_argument("--cook", type=Path, help="another cook than the preset's")
parser.add_argument("--out", type=Path, default=Path("build/biome-ground"))
options = parser.parse_args()

BUILD = options.build_dir / "source"
SOURCE, CONTENT = options.out / "source", options.out / "content"
HALF = 256  # the ground's, two clusters by two of a tile each
LOWEST, HIGHEST = -16.0, 49.535
MEET = (-160, 110)  # where the three meet, by x and z
LAKE, POOL = (52, 98), (-62, 158)  # the sample draws its two waters on them
EYE = 1.7

# The kinds of each biome: the models, how many a square metre, and what else its file says.
GRASS = ["grass-tuft", "grass-spread"]
LONG = ["long-grass", "long-grass-seeds", "long-grass-young", "long-grass-sparse"]
REED = ["reed", "reed-young", "reed-sparse", "reed-broken"]
SOFT = "sway: 0.05\ntint: 0.7\nthrough: 0.45\nshade: 0.35\nlevels: [6, 14, 30]\ndistance: 70\n"
LOW = "grouped: true\nsway: 0.02\ntint: 0\nthrough: 0.4\nshade: 0.1\nlevels: [5, 11, 24]\ndistance: 50\n"
TALL = "sway: 0.03\ntint: 0.15\nthrough: 0.4\nshade: 0.35\nlevels: [8, 20, 40]\ndistance: 90\n"
DRY = "sway: 0.04\ntint: 0.3\nthrough: 0.4\nshade: 0.06\nlevels: [6, 14, 30]\ndistance: 70\n"
MEADOW = {
    "meadow-grass": (GRASS, 32, SOFT + "scale: [0.8, 1.4]\nvary: [9, 0.35]\nclumps: [2.5, 0.5]\n", 1),
    "meadow-daisy": (["daisy"], 7, LOW + "clumps: [7, 0]\n", 0.12),
    "meadow-poppy": (["poppy"], 5, LOW + "clumps: [6, 0]\n", 0.1),
    "meadow-clover": (["clover", "clover-flowers"], 24, LOW + "clumps: [2.2, 0]\n", 0.15),
    "meadow-long": (LONG, 10, SOFT + "grouped: true\nyoung: 0.6\nclumps: [4, 0]\n", 0.1),
}
HEATH = {
    "heath-fern": (["fern"], 3, TALL + "scale: [0.7, 1.5]\nclumps: [4, 0.6]\n", 1),
    "heath-shrub": (["shrub"], 0.6, TALL + "grouped: true\nscale: [0.6, 1.6]\nclumps: [9, 0]\n", 0.35),
    "heath-moss": (["clover"], 30, LOW + "scale: [0.5, 0.9]\nclumps: [3, 0]\n", 0.4),
    "heath-grass": (["grass-tuft"], 14, SOFT + "scale: [0.9, 1.6]\ndry: [0.2, 0.17, 0.08, 0.15]\n", 0.7),
    "heath-small-fern": (["fern"], 5, TALL + "scale: [0.25, 0.5]\nclumps: [2, 0.7]\n", 0.5),
}
STEPPE = {
    "steppe-grass": (LONG, 7, DRY + "scale: [0.4, 0.9]\ndry: [0.36, 0.28, 0.13, 0.5]\nclumps: [2, 0.8]\n", 0.5),
    "steppe-pebble": (["pebble"], 6, "living: false\nsway: 0\ntint: 0.2\nthrough: 0\nshade: 0.03\nscale: [0.4, 2.2]\n"
                      "lean: 40\nlevels: [20]\ndistance: 60\nclumps: [3, 0.8]\n", 0.7),
    "steppe-stalks": (["dead-stalks"], 0.8, DRY + "clumps: [5, 0.6]\n", 0.5),
    "steppe-scrub": (["shrub"], 0.25, DRY + "scale: [0.3, 0.8]\ndry: [0.3, 0.26, 0.13, 0.5]\nclumps: [12, 0.3]\n", 0.6),
    "steppe-tuft": (["grass-tuft"], 9, DRY + "scale: [0.4, 0.8]\ndry: [0.4, 0.33, 0.16, 0.5]\n", 0.5),
}
MARSH = {
    "marsh-reed": (REED, 12, TALL + "depth: [-0.5, 0.6]\nshore: 9\nscale: [0.5, 1.4]\nyoung: 0.5\n", 1),
    "marsh-sedge": (LONG, 12, SOFT + "scale: [0.8, 1.4]\nclumps: [2, 0.6]\n", 0.8),
    "marsh-weed": (["water-weed"], 10, LOW + "depth: [0.8, 6]\n", 0.5),
    "marsh-fern": (["fern"], 1.5, TALL, 0.3),
    "marsh-stone": (["pebble"], 2, "living: false\nsway: 0\nthrough: 0\nshade: 0\ndistance: 40\n", 0.5),
}


def noise(x, z, size, seed):
    """Smooth noise from -1 to 1, a value every size metres."""
    values = np.random.Generator(np.random.PCG64(seed)).uniform(-1, 1, (64, 64))
    u, v = (x + HALF) / size + 1, (z + HALF) / size + 1
    i, j = np.floor(u).astype(int), np.floor(v).astype(int)
    a, b = u - i, v - j
    a, b = a * a * (3 - 2 * a), b * b * (3 - 2 * b)
    values = np.tile(values, (16, 16))
    top = values[j, i] * (1 - a) + values[j, i + 1] * a
    low = values[j + 1, i] * (1 - a) + values[j + 1, i + 1] * a
    return top * (1 - b) + low * b


def height(x, z):
    """Low swells, level about the sample's course, with a dip for each of its waters."""
    swell = 2.5 * noise(x, z, 90, 1) + 0.7 * noise(x, z, 27, 2) + 0.08 * noise(x, z, 5, 3)
    course = np.clip((np.maximum(np.abs(x), np.abs(z + 20)) - 50) / 50, 0, 1)
    h = swell * course * course * (3 - 2 * course)
    for (px, pz), wide, deep in ((LAKE, 34, 5.5), (POOL, 18, 2.8)):
        near = np.clip(1 - np.hypot(x - px, z - pz) / wide, 0, 1)
        h = h * (1 - np.minimum(near * 3, 1)) - deep * near * near * (3 - 2 * near)
    return h


def countries(x, z):
    """Which is where: 0 the meadow, 1 the heath and 2 the steppe, three ways out from where they meet."""
    u = x - MEET[0] + 12 * noise(x, z, 30, 4) + 3 * noise(x, z, 8, 5)
    v = z - MEET[1] + 12 * noise(x, z, 30, 6) + 3 * noise(x, z, 8, 7)
    turn = np.degrees(np.arctan2(v, u)) % 360
    clear = (x + 14 * noise(x, z, 24, 11) < -72) & (z + 14 * noise(x, z, 24, 12) > 22)  # of the course and the wood
    return np.where(turn < 110, 1, np.where(turn < 230, 2, 0)) * clear


def blurred(mask, metres):
    """A mask gone soft over some metres, by its means along each axis, twice."""
    for axis in (0, 1, 0, 1):
        padded = np.pad(mask, [(metres, metres) if a == axis else (0, 0) for a in (0, 1)], mode="edge")
        total = np.cumsum(padded, axis=axis)
        ahead, behind = np.take(total, range(2 * metres, total.shape[axis]), axis), np.take(
            total, range(0, total.shape[axis] - 2 * metres), axis)
        mask = (ahead - behind) / (2 * metres)
    return mask


def pebble(path):
    """A flat stone of 40 triangles, in metres."""
    random = np.random.Generator(np.random.PCG64(8))
    rings = [(0.0, -0.01), (0.05, 0.0), (0.045, 0.025), (0.0, 0.035)]
    places, faces = [], []
    for radius, up in rings[1:3]:
        for side in range(10):
            turn = side / 10 * 2 * np.pi
            places.append([radius * np.cos(turn) * random.uniform(0.85, 1.15), up, 0.75 * radius * np.sin(turn)])
    places += [[0, rings[0][1], 0], [0, rings[3][1], 0]]
    for side in range(10):
        a, b = side, (side + 1) % 10
        faces += [(a, a + 10, b), (b, a + 10, b + 10), (20, a, b), (21, b + 10, a + 10)]
    places = np.array(places, np.float32)
    normals = (places - [0, 0.012, 0]) * [1, 2.5, 1.6]
    normals = (normals / np.linalg.norm(normals, axis=1)[:, None]).astype(np.float32)
    indices = np.array(faces, np.uint16)
    parts = [places.tobytes(), normals.tobytes(), indices.tobytes()]
    views, at = [], 0
    for part, target in zip(parts, (34962, 34962, 34963)):
        views.append({"buffer": 0, "byteOffset": at, "byteLength": len(part), "target": target})
        at += len(part)
    gltf = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": "pebble"}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 2, "material": 0}]}],
        "materials": [{"name": "pebble"}],
        "buffers": [{"byteLength": at}],
        "bufferViews": views,
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": len(places), "type": "VEC3",
             "min": places.min(0).tolist(), "max": places.max(0).tolist()},
            {"bufferView": 1, "componentType": 5126, "count": len(places), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5123, "count": indices.size, "type": "SCALAR"},
        ],
    }
    text = json.dumps(gltf).encode()
    text += b" " * (-len(text) % 4)
    data = b"".join(parts)
    data += b"\0" * (-len(data) % 4)
    path.write_bytes(
        struct.pack("<III", 0x46546C67, 2, 28 + len(text) + len(data))
        + struct.pack("<II", len(text), 0x4E4F534A) + text
        + struct.pack("<II", len(data), 0x004E4942) + data
    )


def sequence(name, duration, rail, look, fov=60):
    (SOURCE / f"cinematics/{name}.sequence.yaml").write_text(
        f"version: 1\nshots:\n  - duration: {duration}\n    easing: linear\n    rail: {json.dumps(rail)}\n"
        f"    lookAt: {json.dumps(look)}\n    fov: [{fov}]\n"
    )


shutil.rmtree(SOURCE, ignore_errors=True)
shutil.copytree(BUILD / "samples/ground/assets-source", SOURCE)
hills = SOURCE / "terrain/hills"
shutil.rmtree(hills)
for laid in ("roads", "landforms"):  # laid over the hills, and not on this ground
    shutil.rmtree(SOURCE / "defs" / laid)
pebble(SOURCE / "models/plants/pebble.glb")
(SOURCE / "materials/plants/pebble.material.yaml").write_text(
    "version: 1\nprogram: mesh\nparameters:\n  - {name: baseColor, value: [0.33, 0.3, 0.26, 1]}\n"
    "  - {name: metallicRoughness, value: [0, 0.85, 0, 0]}\n"
)

biomes = {"meadow": MEADOW, "heath": HEATH, "steppe": STEPPE} | ({} if options.few else {"marsh": MARSH})
(SOURCE / "defs/biomes").mkdir()
for biome, kinds in biomes.items():
    kinds = dict(list(kinds.items())[: 4 if options.few else None])
    for kind, (models, density, rules, _) in kinds.items():
        listed = ", ".join(f"models/plants/{model}.glb" for model in models)
        (SOURCE / f"defs/plants/{kind}.yaml").write_text(
            f"version: 1\nmodels: [{listed}]\ndensity: {density}\n{rules}"
        )
    grows = "".join(f"  - {{plant: {kind}, share: {share}}}\n" for kind, (*_, share) in kinds.items())
    (SOURCE / f"defs/biomes/{biome}.yaml").write_text(f"version: 1\ngrows:\n{grows}")

marsh = "" if options.few else "  - {biome: marsh, shore: [22, 8], water: [fresh]}\n"
(SOURCE / "terrain/hills.terrain.yaml").write_text(
    f"version: 1\nlowest: {LOWEST}\nhighest: {HIGHEST}\nspacing: 1\nsquares: {HALF}\ntiles: 1\n"
    "materials:\n  - {material: grass, surface: grass}\n  - {material: dirt, surface: earth}\n"
    "  - {material: sand, surface: earth}\n  - {material: dead-earth, surface: earth}\n"
    f"{'' if options.biomes == 'on' else 'plants: [grass, clover, daisy, poppy]'}\n"
    f"biomes:\n  - {{biome: meadow}}\n{marsh}  - {{biome: heath}}\n  - {{biome: steppe}}\n"
    f"border: {options.border}\ngrowByBiome: {'true' if options.biomes == 'on' else 'false'}\n"
    f"water:\n  - {{middle: {list(LAKE)}, size: [60, 60], height: -3}}\n"
    f"  - {{middle: {list(POOL)}, size: [30, 30], height: -1.3, kind: barren, dead: 8, ground: dead-earth}}\n"
)
for row in (-1, 0):
    for column in (-1, 0):
        z, x = np.mgrid[0 : HALF + 1, 0 : HALF + 1] + np.array([row * HALF, column * HALF])[:, None, None]
        metres = height(x.astype(float), z.astype(float))
        samples = np.round((metres - LOWEST) / (HIGHEST - LOWEST) * 65535).astype(np.uint16)
        hills.mkdir(exist_ok=True)
        Image.fromarray(samples).save(hills / f"r{row}-c{column}.png")

# The countries over the whole ground, a texel a metre, and then the materials of two of them, which are soft.
z, x = np.mgrid[-HALF:HALF, -HALF:HALF] + 0.5
where = countries(x, z)
paints = {f"biomes/{name}": ((where == index) * 255.0) for index, name in ((1, "heath"), (2, "steppe"))}
fine = np.kron(where, np.ones((2, 2)))
fz, fx = (np.mgrid[0 : 4 * HALF, 0 : 4 * HALF] + 0.5) / 2 - HALF
grain = 0.5 + 0.35 * noise(fx, fz, 7, 9) + 0.15 * noise(fx, fz, 2.3, 10)
paints["dirt"] = 255 * np.clip(blurred((fine > 0) * 1.0, 20) * 1.7 - grain, 0, 1)
paints["sand"] = 255 * np.clip(blurred((fine == 2) * 1.0, 20) * 2.2 - grain, 0, 1)
for name, paint in paints.items():
    side = paint.shape[0] // 2
    (hills / name).mkdir(parents=True)
    for row in (-1, 0):
        for column in (-1, 0):
            part = paint[(row + 1) * side : (row + 2) * side, (column + 1) * side : (column + 2) * side]
            Image.fromarray(np.round(part).astype(np.uint8)).save(hills / name / f"r{row}-c{column}.png")


def over(x, z, up):
    return [x, round(float(height(np.array(float(x)), np.array(float(z)))) + up, 2), z]


X, Z = MEET
sequence("biome-eye", 600, [over(X - 34, Z - 24, EYE)], over(X + 6, Z + 14, 0.3))
sequence("biome-along", 600, [over(X + 42, Z - 12, EYE)], over(X + 30, Z + 16, 0.2))
sequence("biome-high", 600, [over(X - 26, Z - 26, 16)], over(X + 4, Z + 4, 0))
sequence("biome-down", 600, [over(X, Z - 1, 28)], over(X, Z, 0))
sequence("biome-marsh", 600, [over(LAKE[0] + 32, LAKE[1] + 24, EYE)], over(LAKE[0] + 6, LAKE[1], 2))
# Along the heath's side of the meadow and on over the steppe's.
sequence("biome-pan", 12, [over(X + 44, Z - 34, 4), over(X, Z - 38, 5), over(X - 44, Z - 30, 4)],
         [over(X + 30, Z + 8, 0), over(X - 28, Z + 10, 0)])

cook = options.cook or BUILD / "tools/cook/jettison_cook"
# What is the sample's own is cooked already, and the cook's record says so.
shutil.rmtree(CONTENT, ignore_errors=True)
shutil.copytree(BUILD / "samples/ground/assets", CONTENT)
subprocess.run([cook, SOURCE, CONTENT], check=True)
print(f"{CONTENT}: biomes {options.biomes}, {'three of four kinds' if options.few else 'four of five kinds'}")
