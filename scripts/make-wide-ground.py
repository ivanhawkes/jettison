#!/usr/bin/env python3
# Makes a ground kilometres square to try clusters on (docs/terrain.md, "Clusters"), in the build tree and never
# committed: the ground sample's content with its hills run on into made-up ones, a sample a metre, 4 by 4 tiles a
# cluster, the same bytes every run. Cooks it, which takes some minutes for 8 km and 2 GB of disk. Run from the
# repository's root, with the preset's ground sample built:
#
#   python3 scripts/make-wide-ground.py [--preset clang-release] [--clusters 8] [--out build/wide-ground]
#
# Then build/<preset>/source/samples/ground/ground --content build/wide-ground/content drives over it, and the
# console's "sequence cross" flies over it from edge to edge at 50 m/s, 40 m up, as "sequence slant" does from
# corner to corner; "sequence vista" stands still on a height. Two roads go over it from edge to edge, meeting west of
# the sample's hills, with places of interest beside them, each in the group of its cluster: "sequence along" flies along
# the first road past them, at the same speed and 14 m up.
import argparse
import functools
import heapq
import json
import math
import shutil
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image

parser = argparse.ArgumentParser()
parser.add_argument("--preset", default="clang-release")
parser.add_argument("--clusters", type=int, default=8, help="along a side, an even number")
parser.add_argument("--out", type=Path, default=Path("build/wide-ground"))
options = parser.parse_args()

SQUARES = 1024  # a cluster's side
SAMPLE_HALF = 256  # the sample's own hills', which are its middle
LOWEST, STEP = -160.0, 0.005  # so level ground is 0
SPEED = 50.0  # the flights', in metres a second
OVER = 40.0  # and how far over the ground
BUILD = Path("build") / options.preset / "source"
SAMPLE = BUILD / "samples/ground"
SOURCE, CONTENT = options.out / "source", options.out / "content"
HALF = options.clusters // 2 * SQUARES
TEST_CONTENT = Path("source/test/content")  # whose crate, lamps and trims the places are made of

# Of the roads, in metres and degrees: how far apart the places their way is sought by are and their nodes; how steep they
# are laid, which between two nodes may be half as much again; and how much shoulder a metre up or down gets.
WAY, NODE = 32, 96
LAID, STEEPEST = 5.0, 9.0
SHOULDER, SHOULDER_A_METRE, WIDEST_SHOULDER = 8.0, 3.0, 90.0
ROAD_WIDTH = 8.0
KEEP_OFF = 330  # and how far from the middle they stay, clear of the sample's hills
CROSSING = (-352, 352)
LOW = 14.0  # how far over the road its flight is
LOOK_AHEAD = 60.0


@functools.cache
def noise_values(size, seed):
    n = int(2 * HALF / size) + 3
    return np.random.Generator(np.random.PCG64(seed)).uniform(-1, 1, (n, n))


def noise(x, z, size, seed):
    """Smooth noise from -1 to 1, a value every size metres."""
    values = noise_values(size, seed)
    u, v = (x + HALF) / size, (z + HALF) / size
    i, j = np.floor(u).astype(int), np.floor(v).astype(int)
    a, b = u - i, v - j
    a, b = a * a * (3 - 2 * a), b * b * (3 - 2 * b)
    top = values[j, i] * (1 - a) + values[j, i + 1] * a
    low = values[j + 1, i] * (1 - a) + values[j + 1, i + 1] * a
    return top * (1 - b) + low * b


def sample_heights():
    side = SAMPLE_HALF
    whole = np.zeros((2 * side + 1, 2 * side + 1))
    for row in (-1, 0):
        for column in (-1, 0):
            image = np.asarray(Image.open(SAMPLE / f"assets-source/terrain/hills/r{row}-c{column}.png"))
            r, c = (row + 1) * side, (column + 1) * side
            whole[r : r + side + 1, c : c + side + 1] = image * 0.001 - 16.0
    return whole


SAMPLE_HEIGHTS = sample_heights()


def height(x, z):
    """The ground's height at whole metres."""
    from_middle = np.maximum(np.abs(x), np.abs(z))
    out = np.clip((from_middle - 180) / 76, 0, 1)
    out = out * out * (3 - 2 * out)
    far = np.clip((from_middle - 180) / 900, 0, 1)
    ridges = 1 - np.abs(noise(x, z, 1500, 1))
    h = far * (150 * ridges**3 - 55 + 45 * noise(x, z, 700, 2)) + 14 * noise(x, z, 260, 3) * np.sqrt(far)
    h += 4 * noise(x, z, 80, 4) + 1.2 * noise(x, z, 24, 5) + 0.15 * noise(x, z, 5, 6)
    inside = np.clip(np.stack([z, x]) + SAMPLE_HALF, 0, 2 * SAMPLE_HALF).astype(int)
    h = out * h + (1 - out) * SAMPLE_HEIGHTS[inside[0], inside[1]]
    for (px, pz), radius, level in PLOTS:
        away = np.clip((np.hypot(x - px, z - pz) - radius) / radius, 0, 1)
        h = level + (h - level) * away * away * (3 - 2 * away)
    return h


PLOTS = []  # the level ground places stand on: its middle, how far it is level, and its height


def height_at(x, z):
    return float(height(np.array([[float(x)]]), np.array([[float(z)]]))[0, 0])


def way(stops):
    """The easiest way over the ground by some places, as points WAY apart: a climb costs by its square."""
    n = 2 * HALF // WAY + 1
    z, x = np.mgrid[0:n, 0:n] * WAY - HALF
    ground = height(x, z)
    shut = (np.maximum(abs(x), abs(z)) < KEEP_OFF) | (np.maximum(abs(x), abs(z)) > HALF - 2 * WAY)
    steps = [(a, b) for a in range(-2, 3) for b in range(-2, 3) if math.gcd(a, b) == 1]
    legs = []
    for start, end in zip(stops, stops[1:]):
        start, end = (tuple((place[axis] + HALF) // WAY for axis in (1, 0)) for place in (start, end))
        cost, came, queue = {start: 0.0}, {}, [(0.0, start)]
        while queue:
            so_far, here = heapq.heappop(queue)
            if here == end:
                break
            if so_far > cost[here]:
                continue
            for a, b in steps:
                there = here[0] + a, here[1] + b
                if not (0 <= there[0] < n and 0 <= there[1] < n) or shut[there]:
                    continue
                far = math.hypot(a, b) * WAY
                grade = (ground[there] - ground[here]) / far / math.tan(math.radians(LAID))
                price = so_far + far * (1 + 2 * grade * grade)
                if price < cost.get(there, math.inf):
                    cost[there], came[there] = price, here
                    heapq.heappush(queue, (price, there))
        leg = [end]
        while leg[-1] != start:
            leg.append(came[leg[-1]])
        points = np.array(leg[::-1], float)[:, ::-1] * WAY - HALF
        # Rounded off, its ends where they are, and then a node every NODE metres.
        for _ in range(6):
            points[1:-1] = (points[:-2] + 2 * points[1:-1] + points[2:]) / 4
        along = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(points, axis=0).T))])
        at = np.linspace(0, along[-1], round(along[-1] / NODE) + 1)
        nodes = np.stack([np.interp(at, along, points[:, axis]) for axis in (0, 1)], 1)
        legs.append(nodes if not legs else nodes[1:])
    return np.concatenate(legs)


def lay(nodes, held):
    """The nodes' heights: near the ground's, no steeper than LAID, and level about the places held to a height."""
    ground = np.array([height_at(*node) for node in nodes])
    along = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(nodes, axis=0).T))])
    climb = math.tan(math.radians(LAID)) * abs(along[:, None] - along)
    laid = ((ground + climb).min(1) + (ground - climb).max(1)) / 2
    for (x, z), radius, level in held:
        away = np.maximum(np.hypot(nodes[:, 0] - x, nodes[:, 1] - z) - radius, 0) * math.tan(math.radians(LAID))
        laid = np.clip(laid, level - away, level + away)
    return laid


def handles(nodes):
    """Each node's handle ahead, on a curve through them all; the one behind is the same turned about."""
    ahead = np.zeros_like(nodes)
    ahead[1:-1] = (nodes[2:] - nodes[:-2]) / 6
    return ahead


def write_road(name, nodes, laid):
    out = handles(nodes)
    lines = []
    for index, (x, z) in enumerate(nodes):
        # The most the ground is off it, as far as half way to the nodes beside it.
        off = 0.0
        for beside in (index - 1, index + 1):
            if 0 <= beside < len(nodes):
                for share in (0, 0.25, 0.5):
                    px, pz = nodes[index] + share * (nodes[beside] - nodes[index])
                    off = max(off, abs(height_at(px, pz) - laid[index] - share * (laid[beside] - laid[index])))
        shoulder = min(SHOULDER + SHOULDER_A_METRE * off, WIDEST_SHOULDER)
        ox, oz = (round(float(value), 2) for value in out[index])
        lines.append(
            f"  - {{place: [{x:.1f}, {laid[index]:.2f}, {z:.1f}], in: [{-ox}, {-oz}], out: [{ox}, {oz}], "
            f"width: {ROAD_WIDTH:g}, bank: 0, shoulder: {shoulder:.1f}}}\n"
        )
    (SOURCE / f"defs/roads/hills/{name}.yaml").write_text(
        "version: 1\nmaterial: tarmac\nshoulder: gravel\nstrip: road-strip\nrepeat: 16\n"
        f"steepest: {STEEPEST:g}\nmostBank: 8\nnodes:\n" + "".join(lines)
    )


class Places:
    """The parts of the places, by the cluster each stands on, whose group they go in."""

    def __init__(self):
        self.parts = {}

    def add(self, x, y, z, scale, turn=(0, 0), light=None, **mesh):
        place = math.floor(z / SQUARES), math.floor(x / SQUARES)
        parts = self.parts.setdefault(place, [{"id": "place"}])
        at = [round(float(value), 3) for value in (x - place[1] * SQUARES, y, z - place[0] * SQUARES)]
        part = {"id": f"part-{len(parts)}", "parent": "place"}
        # Leant about its own x and then turned about y, as a scene's angles, which go the other way about.
        lean, about = turn
        angles = (
            math.atan2(math.sin(lean), math.cos(about) * math.cos(lean)),
            math.asin(math.sin(about) * math.cos(lean)),
            math.atan2(-math.sin(about) * math.sin(lean), math.cos(about)),
        )
        part["transform"] = {"translation": at, "rotation": [round(a, 5) for a in angles], "scale": scale}
        part.update({"light": light} if light else {"mesh": mesh})
        parts.append(part)

    def box(self, x, y, z, scale, color, turn=0.0, lean=0.0, **more):
        """A box by its middle's foot and its half-extents, its foot sunk a metre for the ground's unevenness."""
        self.add(
            x, y + scale[1] - 1, z, [scale[0], scale[1] + 1, scale[2]], (lean, turn), shape="box", color=color, **more
        )

    def write(self):
        for (row, column), parts in self.parts.items():
            path = SOURCE / f"groups/terrain/hills/r{row}-c{column}.yaml"
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("version: 3\nentities:\n" + "".join(f"  - {json.dumps(part)}\n" for part in parts))


def house(places, x, y, z, turn, color):
    c, s = math.cos(turn), math.sin(turn)
    places.box(x, y, z, [6, 3, 4], color, turn, material="materials/ground/concrete.material.yaml")
    for side in (-1, 1):
        # A slope of the roof, along the house.
        places.add(
            x + side * 2.1 * s,
            y + 7.3,
            z + side * 2.1 * c,
            [6.4, 0.15, 2.9],
            (side * 0.6, turn),
            shape="box",
            color=[0.35, 0.12, 0.08],
        )
    places.box(x + 4 * c, y + 6, z - 4 * s, [0.5, 2, 0.5], [0.3, 0.3, 0.3], turn)


def lamp(places, x, y, z):
    places.box(x, y, z, [0.12, 3, 0.12], [0.2, 0.2, 0.22])
    places.add(
        x,
        y + 6.2,
        z,
        [0.3, 0.3, 0.3],
        shape="sphere",
        color=[1, 0.85, 0.6],
        material="materials/effects/lamp.material.yaml",
    )
    warm = {"type": "point", "color": [1, 0.8, 0.55], "lumens": 20000, "range": 15, "active": True}
    places.add(x, y + 5.6, z, [1, 1, 1], light=warm)


def crate(places, x, y, z, half, turn=0.0):
    places.add(x, y + half, z, [half] * 3, (0, turn), model="models/crate.glb")


def furnish(places, first, second, laid):
    """Six places, five beside the first road and one that crosses a join along it, told apart from the air."""
    for (x, z), _, y in PLOTS[:1]:  # the settlement at the crossing
        colors = [[0.75, 0.7, 0.6], [0.8, 0.8, 0.78], [0.6, 0.45, 0.35], [0.55, 0.62, 0.68]]
        for index in range(16):
            across, down = (index % 4 - 1.5) * 26, (index // 4 - 1.5) * 26
            if min(min(math.hypot(x + across - a, z + down - b) for a, b in road) for road in (first, second)) > 16:
                house(
                    places,
                    x + across,
                    y,
                    z + down,
                    (index * 5 % 7) * 0.1 - 0.3 + index % 2 * math.pi / 2,
                    colors[index % 4],
                )
        for a, b in ((-9, -9), (9, 9), (-9, 9), (9, -9)):
            lamp(places, x + a, y, z + b)
    for (x, z), _, y in PLOTS[1:2]:  # a tower on a height, banded red and white
        for band in range(8):
            wide = 5 - band * 0.4
            places.add(
                x,
                y + 4 * band + 2,
                z,
                [wide, 2.05, wide],
                shape="cylinder",
                color=[0.7, 0.06, 0.04] if band % 2 else [0.9, 0.9, 0.88],
            )
        places.add(
            x,
            y + 33,
            z,
            [1.6, 1, 1.6],
            shape="cylinder",
            color=[1, 1, 1],
            material="materials/effects/beacon.material.yaml",
        )
    for (x, z), _, y in PLOTS[2:3]:  # a yard with ramps
        places.add(
            x, y, z, [26, 0.15, 26], shape="box", color=[1, 1, 1], material="materials/ground/concrete.material.yaml"
        )
        for index in range(4):
            places.add(
                x - 18 + 12 * index,
                y + 0.6 + 0.5 * index,
                z - 8,
                [3, 0.2, 8],
                (0.1 + 0.07 * index, 0),
                shape="box",
                color=[0.85, 0.55, 0.05],
            )
        for index in range(18):
            crate(places, x - 20 + index % 6 * 3, y + 0.15 + index // 6 * 2, z + 16, 1)
    for (x, z), _, y in PLOTS[3:4]:  # a ring of standing stones
        for index in range(14):
            turn = index / 14 * 2 * math.pi
            places.box(
                x + 24 * math.cos(turn),
                y,
                z + 24 * math.sin(turn),
                [1.6, 3 + index * 5 % 4 * 0.6, 0.9],
                [0.5, 0.5, 0.48],
                math.pi / 2 - turn,
                0.05,
                material="materials/ground/rock.material.yaml",
            )
        places.box(x, y, z, [3.5, 0.7, 1.8], [0.4, 0.4, 0.4], 0.4, material="materials/ground/rock.material.yaml")
    for (x, z), _, y in PLOTS[4:5]:  # a landing field with three landers on their pads
        for index in range(3):
            px, pz = x - 26 + 26 * index, z + (index % 2) * 14
            places.add(px, y + 0.1, pz, [8, 0.15, 8], shape="cylinder", color=[0.25, 0.26, 0.28])
            places.add(px, y + 0.25, pz, [4, 4, 4], (0, index), model="models/lander.glb")
            lamp(places, px + 9, y, pz + 9)
    # Posts along both sides of the first road, over the join at x = 1024.
    for index in np.flatnonzero((first[:, 0] > 700) & (first[:, 0] < 1500))[:-1]:
        for share in np.arange(0, 1, 0.25):
            (x, z), (dx, dz) = first[index] + share * (first[index + 1] - first[index]), first[index + 1] - first[index]
            y = laid[index] + share * (laid[index + 1] - laid[index])
            for side in (-1, 1):
                px, pz = (x, z) + side * (ROAD_WIDTH / 2 + 2.5) * np.array([-dz, dx]) / math.hypot(dx, dz)
                places.box(px, y, pz, [0.15, 1, 0.15], [0.9, 0.9, 0.9])
                places.add(
                    px,
                    y + 2.1,
                    pz,
                    [0.17, 0.2, 0.17],
                    shape="box",
                    color=[0.8, 0.05, 0.03] if side > 0 else [1, 0.6, 0],
                )


def beside(road, x, off):
    """The road's node nearest an x, and a place so far to its right."""
    index = int(abs(road[:, 0] - x).argmin())
    dx, dz = road[min(index + 1, len(road) - 1)] - road[index - 1]
    return index, tuple(float(value) for value in road[index] + off * np.array([-dz, dx]) / math.hypot(dx, dz))


def flight_along(name, nodes, laid):
    """A flight along a road, looking some way ahead of itself down it."""
    out, points = handles(nodes), []
    for index in range(len(nodes) - 1):
        a, d = nodes[index], nodes[index + 1]
        b, c = a + out[index], d - out[index + 1]
        for t in (0, 0.5):
            x, z = (1 - t) ** 3 * a + 3 * t * (1 - t) ** 2 * b + 3 * t * t * (1 - t) * c + t**3 * d
            points.append([float(x), float(laid[index] + t * (laid[index + 1] - laid[index])), float(z)])
    points = np.array(points)
    along = np.concatenate([[0], np.cumsum(np.linalg.norm(np.diff(points, axis=0), axis=1))])
    points[:, 1] += LOW
    end = along[-1] - LOOK_AHEAD
    rail = points[along <= end]
    length = along[len(rail) - 1]
    aims = [
        {
            "time": round(at / SPEED, 2),
            "at": [
                round(float(np.interp(at + LOOK_AHEAD, along, points[:, axis])) - (axis == 1) * LOW, 1)
                for axis in range(3)
            ],
        }
        for at in np.arange(0, length, SPEED)
    ]
    (SOURCE / f"cinematics/{name}.sequence.yaml").write_text(
        f"version: 1\nshots:\n  - duration: {length / SPEED:.1f}\n    easing: linear\n    rail: {np.round(rail, 1).tolist()}\n"
        f"    lookAt: {json.dumps(aims)}\n    fov: [65]\n"
    )


def flight(name, start, end):
    """A flight from one place to another, over the ground there is."""
    length = math.dist(start, end)
    points = []
    for along in np.arange(0, length + 1, 256):
        way = along / length
        x, z = (start[axis] + way * (end[axis] - start[axis]) for axis in (0, 1))
        near = [
            height(np.array([[round(x + dx)]]), np.array([[round(z + dz)]]))[0, 0]
            for dx in range(-128, 129, 64)
            for dz in range(-128, 129, 64)
        ]
        points.append([round(float(value), 1) for value in (x, max(near) + OVER, z)])
    ahead = [end[axis] + 1000 * (end[axis] - start[axis]) / length for axis in (0, 1)]
    look = [round(ahead[0], 1), 0, round(ahead[1], 1)]
    (SOURCE / f"cinematics/{name}.sequence.yaml").write_text(
        f"version: 1\nshots:\n  - duration: {length / SPEED:.1f}\n    easing: linear\n    rail: {points}\n    lookAt: {look}\n"
        "    fov: [60]\n"
    )


assert options.clusters >= 2 and options.clusters % 2 == 0
shutil.rmtree(SOURCE, ignore_errors=True)
shutil.copytree(SAMPLE / "assets-source", SOURCE)
hills = SOURCE / "terrain/hills"
shutil.rmtree(hills)
hills.mkdir()
text = (SOURCE / "terrain/hills.terrain.yaml").read_text()
for old, new in (
    ("lowest: -16", f"lowest: {LOWEST:g}"),
    ("highest: 49.535", f"highest: {LOWEST + 65535 * STEP:g}"),
    ("squares: 256\ntiles: 1", "squares: 256\ntiles: 4"),
):
    assert old in text
    text = text.replace(old, new)
(SOURCE / "terrain/hills.terrain.yaml").write_text(text)

# The ways first, by the ground as it is; then the level ground of the places, by the road beside each; then the roads'
# heights, to meet that and each other.
edge = HALF - 2 * WAY
first = way([(-edge, 640), CROSSING, (CROSSING[1], CROSSING[1]), (edge, 640)])
second = way([(-640, -edge), CROSSING, (640, edge)])
rough = lay(first, [])
for x, off, radius in ((CROSSING[0], 0, 60), (-1000, None, 12), (2400, 75, 40), (-1900, -70, 36), (-2900, 80, 48)):
    index, place = beside(first, x * HALF / 4096 if off != 0 else x, off or 0)
    if off is None:  # the highest ground near the road there
        z, x = np.mgrid[-300:301:20, -300:301:20]
        near = height(x + place[0], z + place[1]) - 1000 * (np.hypot(x, z) < 90)
        best = np.unravel_index(near.argmax(), near.shape)
        place = float(x[best] + place[0]), float(z[best] + place[1])
        PLOTS.append((place, radius, float(near.max())))
    else:
        PLOTS.append((CROSSING if off == 0 else place, radius, float(rough[index])))
level = [(place, 2 * radius, height) for place, radius, height in PLOTS[:1] + PLOTS[2:]]
laid = lay(first, level)
write_road("west-east", first, laid)
write_road("north-south", second, lay(second, level[:1]))
places = Places()
furnish(places, first, second, laid)
places.write()
flight_along("along", first, laid)
for of, names in (("materials", ("effects", "trims", "props")), ("textures", ("trims", "props"))):
    for name in names:
        shutil.copytree(TEST_CONTENT / of / name, SOURCE / of / name)
shutil.copy(TEST_CONTENT / "models/crate.glb", SOURCE / "models")

across = range(-options.clusters // 2, options.clusters // 2)
for row in across:
    for column in across:
        z, x = np.mgrid[0 : SQUARES + 1, 0 : SQUARES + 1]
        samples = np.round((height(x + column * SQUARES, z + row * SQUARES) - LOWEST) / STEP)
        assert samples.min() >= 0 and samples.max() <= 65535
        Image.fromarray(samples.astype(np.uint16)).save(hills / f"r{row}-c{column}.png")
flight("cross", (-HALF + 100, 700), (HALF - 100, 700))
flight("slant", (-HALF + 100, -HALF + 100), (HALF - 100, HALF - 100))
top = [round(float(value), 1) for value in (700, height(np.array([[700]]), np.array([[700]]))[0, 0] + 60, 700)]
(SOURCE / "cinematics/vista.sequence.yaml").write_text(
    f"version: 1\nshots:\n  - {{duration: 600, rail: [{top}], lookAt: [3000, 0, 2200], fov: [60]}}\n"
)
subprocess.run([BUILD / "tools/cook/jettison_cook", SOURCE, CONTENT], check=True)
print(f"{CONTENT}: {2 * HALF / 1000:g} km square")
