# Makes the ground sample's tree, a beech some 11 m tall, and its materials' textures, with Blender, headless,
# no window (docs/trees.md):
#
#   blender -b --factory-startup --python scripts/make-tree-models.py [-- textures|tree]
#
# A trunk with its limbs, and three branches of leaves placed many times on it (PARTS), each a model of its own
# in source/samples/ground/assets/models/trees with levels of detail, nodes named _lod0 and on. The trunk has a
# skeleton of few bones. The places are data: groups/trees/beech.yaml, where each branch hangs from an entity at
# the head of its bone. build/trees/beech.blend is the tree whole, of the same parts as instances, to look at
# and edit; it is not committed. With a word it makes the textures or the tree alone.
#
# The limbs grow by a rule: at a turn from each other, near level and hanging where they are low and steeper
# towards the top. What they carry grows by space colonisation, towards points strewn through the crown, each
# of which becomes a branch part. A piece of wood is as thick as what it carries asks (LOAD_POWER).
#
# Lengths are metres and the axes Blender's, its Z up. The seeds are fixed: the same script makes the same files.
import importlib.util
import math
import os
import random
import sys
import tempfile
import bpy
import numpy as np
from mathutils import Matrix, Vector

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
ASSETS = os.path.join(ROOT, 'source', 'samples', 'ground', 'assets')
UP = Vector((0.0, 0.0, 1.0))
# The turn that leaves no two of a row above each other.
GOLDEN = 2.39996

# The crown: its lowest and highest wood, how far out its wood reaches, and how far up it is broadest. The
# branches go on for a metre or so past it.
CROWN_LOW, CROWN_HIGH, CROWN_REACH, CROWN_BROADEST = 2.1, 10.1, 3.9, 0.50
# The trunk: its foot is under the ground, for a slope to stand on, and it forks into two.
FOOT, FORK = -0.45, 4.4
STEP = 0.18
# How much further a point counts that lies behind a piece of wood, and one that lies above or below it: a beech
# reaches out more than up.
TURNING, LEVEL = 1.6, 1.2
# The points the crown's wood grows to, and no two nearer than this.
POINTS, APART = 205, 0.81
# Short twigs along the thin wood, so that it is not bare up to its end.
TWIGS, TWIGS_APART = 85, 0.46

# How thick wood is by the share it carries of all there is: the trunk's radius, and a power near the half that
# would keep the area of the wood the same past every fork, but thinner at the ends.
TRUNK_RADIUS, LOAD_POWER, THINNEST = 0.215, 0.60, 0.007
# What a branch part weighs, as metres of wood.
BRANCH_LOAD = 1.6

# A leaf, a beech's: longer than broad, broadest before its middle, folded along its rib and hanging at its tip.
LEAF_LONG, LEAF_WIDE, LEAF_FOLD, LEAF_HANG = 0.096, 0.066, 0.30, 0.16
# The points of its edge between its foot and its tip, as shares of its length and its breadth.
LEAF_EDGE = ((0.10, 0.27), (0.29, 0.46), (0.55, 0.47), (0.80, 0.27))
# How much of a leaf's normal is the way out of its branch, which makes light fall softly on a crown.
ROUND = 0.35
# For each level: of so many leaves one is kept, and how much larger, so that they cover as much.
LEAF_LEVELS = ((1, 1.0), (1, 1.0), (2, 1.38), (6, 2.3))
# For each level: the length of wood a side of a tube is wide at most, its most sides, and which rings are kept.
WOOD_LEVELS = ((0.055, 24, 1), (0.09, 14, 2), (0.18, 8, 4), (0.4, 5, 8))
# Wood thinner than this at its root has a third of the rings, since no one sees it bend.
FINE_WOOD = 0.005
# Wood thinner than this at its root is left out of a level.
WOOD_LEAST = (0.0, 0.0, 0.012, 0.03)

# The bark's repeat, in metres; the leaves' image is LEAF_CELLS square, a leaf's surface a cell.
BARK_TILE, LEAF_CELLS = 1.0, 4
BARK, LEAF = 'beech-bark', 'beech-leaf'
# The limbs that have a bone, the heaviest, besides the trunk's four; and the length a bone's hold fades over.
LIMB_BONES, BONE_FADE = 8, 0.5


def unit(v):
    return v.normalized() if v.length > 1e-9 else UP.copy()


class Shape:
    """Triangles by material, with a normal, a place in the texture, a tint and a bone's hold a corner."""

    def __init__(self):
        self.places, self.normals, self.uvs, self.tints, self.holds = [], [], [], [], []
        self.faces, self.slots = [], []

    def corner(self, place, normal, uv, tint, hold=None):
        self.places.append(place)
        self.normals.append(normal)
        self.uvs.append(uv)
        self.tints.append(tint)
        self.holds.append(hold)
        return len(self.places) - 1

    def face(self, material, *corners):
        self.faces.append(corners)
        self.slots.append((BARK, LEAF).index(material))

    def tube(self, spine, radii, level, tint, holds=None, flare=None, tip=True):
        """Wood along a spine, its bark's repeats whole round it and as long as they are broad."""
        width, most, every = WOOD_LEVELS[level]
        sides = max(3, min(most, round(2.0 * math.pi * radii[0] / width)))
        repeats = max(1, round(2.0 * math.pi * max(radii) / BARK_TILE))
        if radii[0] < FINE_WOOD:
            every *= 3
        kept = sorted({0, len(spine) - 1, *range(0, len(spine), every)})
        # The first turn of the rings is taken along, so that the bark does not twist.
        side = unit(unit(spine[1] - spine[0]).cross(Vector((0.31, 0.95, 0.05))))
        v, last, before = 0.0, None, None
        for index in kept:
            along = unit(spine[min(index + 1, len(spine) - 1)] - spine[max(index - 1, 0)])
            side = unit(side - along * side.dot(along))
            across = along.cross(side)
            place, radius = spine[index], radii[index]
            if before is not None:
                v += (place - before).length * repeats / (2.0 * math.pi * radius)
            before = place
            ring = []
            for step in range(sides + 1):
                angle = 2.0 * math.pi * (step % sides) / sides
                out = side * math.cos(angle) + across * math.sin(angle)
                wide = radius * (flare(place, out) if flare else 1.0)
                ring.append(self.corner(place + out * wide, out, (step / sides * repeats, v), tint(place, out),
                                        holds[index] if holds else None))
            if last:
                for a in range(sides):
                    self.face(BARK, last[a], last[a + 1], ring[a + 1])
                    self.face(BARK, last[a], ring[a + 1], ring[a])
            last = ring
        if tip:
            end = self.corner(spine[-1] + along * radii[-1], along, (repeats / 2.0, v), tint(spine[-1], along),
                              holds[-1] if holds else None)
            for a in range(sides):
                self.face(BARK, last[a], last[a + 1], end)

    def leaf(self, root, along, up, size, level, tint, middle, cell, curl):
        """One leaf: ten triangles near, and two."""
        along = unit(along)
        up = unit(up - along * up.dot(along))
        across = up.cross(along)
        long, wide = LEAF_LONG * size, LEAF_WIDE * size
        out = unit((root - middle) + UP * 0.4)

        def at(x, y):
            place = root + along * (x * long) + across * (y * wide)
            place += up * (abs(y) * wide * LEAF_FOLD - (LEAF_HANG + curl) * long * x * x)
            own = unit(up + along * (2.0 * (LEAF_HANG + curl) * x) - across * (math.copysign(LEAF_FOLD, y) if y else 0.0))
            if own.dot(out) < 0.0:
                bent = own * (1.0 - ROUND) - out * ROUND
            else:
                bent = own * (1.0 - ROUND) + out * ROUND
            uv = ((cell % LEAF_CELLS + 0.08 + 0.84 * x) / LEAF_CELLS, (cell // LEAF_CELLS + 0.5 + 0.84 * y) / LEAF_CELLS)
            return self.corner(place, unit(bent), uv, tint)

        base, tip = at(0.0, 0.0), at(1.0, 0.0)
        for sign in (1, -1):
            if level == 0:
                rib = at(0.48, 0.0) if sign == 1 else rib
                edge = (base, *(at(x, y * sign) for x, y in LEAF_EDGE), tip)
                parts = tuple((*pair, rib) for pair in zip(edge, edge[1:]))
            else:
                parts = ((base, at(0.42, 0.5 * sign), tip),)
            for part in parts:
                self.face(LEAF, *(part if sign == -1 else part[::-1]))


def object_of(name, shape):
    mesh = bpy.data.meshes.new(name)
    for material in (BARK, LEAF):
        mesh.materials.append(bpy.data.materials.get(material) or bpy.data.materials.new(material))
    mesh.from_pydata(shape.places, [], shape.faces)
    mesh.polygons.foreach_set('material_index', shape.slots)
    mesh.polygons.foreach_set('use_smooth', [True] * len(shape.faces))
    corners = np.zeros(len(mesh.loops), np.int32)
    mesh.loops.foreach_get('vertex_index', corners)
    mesh.uv_layers.new(name='unique').data.foreach_set('uv', np.array(shape.uvs, np.float32)[corners].ravel())
    tint = mesh.color_attributes.new('base', 'FLOAT_COLOR', 'POINT')
    tint.data.foreach_set('color', np.array([(*t, 1.0) for t in shape.tints], np.float32).ravel())
    mesh.normals_split_custom_set_from_vertices(shape.normals)
    # A material nothing uses would be one the engine loads for nothing.
    for slot in reversed(range(2)):
        if slot not in shape.slots:
            mesh.materials.pop(index=slot)
    return bpy.data.objects.new(name, mesh)


# ---- The branches: a stem along X, its leaves' upper side towards Z ----------------------------------------

def leaf_tint(rng):
    light = math.exp(rng.gauss(0.0, 0.16))
    yellow = max(0.0, rng.gauss(0.0, 0.10))
    return (min(1.0, 0.86 * light * (1.0 + 1.2 * yellow)), min(1.0, 0.86 * light * (1.0 + 0.4 * yellow)),
            min(1.0, 0.86 * light * (1.0 - yellow)))


def twig_tint(place, out):
    return (0.62, 0.52, 0.44)


def stem(rng, root, way, up, long, step, hang, zigzag):
    """The places along a twig, which goes from side to side a little at each leaf and hangs towards its end."""
    places, side = [root.copy()], unit(up.cross(way))
    count = max(2, round(long / step))
    for index in range(count):
        way = unit(way - UP * hang * (index + 1) / count + side * zigzag * (1 if index % 2 else -1)
                   + Vector((rng.gauss(0, 0.05), rng.gauss(0, 0.05), rng.gauss(0, 0.04))))
        places.append(places[-1] + way * step)
    return places


def branch(seed, long, offshoots, reach, hang, lift, rolled):
    """A branch part at each level: a stem, offshoots to either side of it in turn, offshoots of the longest of
    those, and leaves all along, to either side in turn, in flat layers as a beech holds them."""
    levels = []
    for level, (keep, larger) in enumerate(LEAF_LEVELS):
        rng = random.Random(seed)
        shape = Shape()
        wood, leaves = [], []

        def leafed(places, up, first):
            for index in range(first, len(places)):
                along = unit(places[index] - places[index - 1])
                side = unit(up.cross(along)) * (1 if index % 2 else -1)
                last = index == len(places) - 1
                way = along if last else along * 0.62 + side * 0.80
                way += Vector((rng.gauss(0, 0.16), rng.gauss(0, 0.16), rng.gauss(-0.24, 0.24)))
                leaves.append((places[index], way,
                               up + Vector((rng.gauss(0, 0.40), rng.gauss(0, 0.40), 0.0)), rng.uniform(0.80, 1.25),
                               leaf_tint(rng), rng.randrange(LEAF_CELLS ** 2), rng.uniform(-0.06, 0.16)))

        def grow(places, radius, up, order):
            total = len(places) - 1
            wood.append((places, [max(0.0011, radius * (1.0 - 0.85 * i / total)) for i in range(total + 1)]))
            leafed(places, up, max(1, total // 4) if order == 0 else 1)

        main = stem(rng, Vector(), Vector((1.0, 0.0, lift)), UP, long, 0.06, hang, 0.10)
        grow(main, 0.0095 * math.sqrt(long / 1.5), UP, 0)
        for index in range(offshoots):
            at = 0.10 + 0.82 * index / offshoots
            place = main[round(at * (len(main) - 1))]
            along = unit(main[min(len(main) - 1, round(at * (len(main) - 1)) + 1)] - place)
            sign = 1 if index % 2 else -1
            # The longest a third of the way along.
            size = reach * (0.35 + 0.65 * math.sin(math.pi * min(1.0, 0.22 + at * 0.80)) ** 1.2) * rng.uniform(0.75, 1.15)
            roll = rng.gauss(0.0, rolled)
            up = Vector((0.0, -math.sin(roll), math.cos(roll)))
            side = unit(up.cross(along)) * sign
            way = unit(along * rng.uniform(0.6, 0.95) + side + UP * rng.gauss(0.05, 0.14))
            places = stem(rng, place, way, up, size, 0.054, hang * 1.3, 0.09)
            grow(places, 0.0042, up, 1)
            if size > 0.42 * reach + 0.12:
                for second in range(2, len(places) - 3, 3):
                    way = unit(places[second + 1] - places[second])
                    side = unit(up.cross(way)) * (1 if second % 2 else -1)
                    grow(stem(rng, places[second], unit(way * 0.9 + side * 0.9), up, size * rng.uniform(0.25, 0.42), 0.052,
                              hang, 0.08), 0.0022, up, 2)
        middle = sum((leaf[0] for leaf in leaves), Vector()) / len(leaves)
        middle.z -= 0.25 * long
        for places, radii in wood:
            if radii[0] >= (0.0, 0.0, 0.0030, 0.0060)[level]:
                shape.tube([p for p in places], radii, level, twig_tint, tip=False)
        for index, (root, way, up, size, tint, cell, curl) in enumerate(leaves):
            if index % keep == 0:
                shape.leaf(root, way, up, size * larger, level, tint, middle, cell, curl)
        levels.append(shape)
    print(f'  {len(leaves)} leaves')
    return levels


# Each: its name, and its seed, length, offshoots, their length, how it hangs, how it lifts and how it is rolled.
PARTS = (('beech-branch', (11, 1.55, 15, 0.58, 0.10, 0.10, 0.22)),
         ('beech-spray', (12, 1.10, 13, 0.45, 0.03, 0.18, 0.45)),
         ('beech-twig', (13, 0.62, 8, 0.30, 0.10, 0.05, 0.25)))


# ---- The trunk, its limbs and what they carry --------------------------------------------------------------

class Wood:
    """The tree's wood as points, each with the one before it."""

    def __init__(self):
        self.at, self.parent, self.way = [], [], []

    def add(self, place, parent):
        self.at.append(place)
        self.parent.append(parent)
        self.way.append(unit(place - self.at[parent]) if parent >= 0 else UP.copy())
        return len(self.at) - 1


def reach_of(z, turn):
    """How far out the crown goes at a height, towards a side: lumps and hollows, no two sides alike."""
    t = (z - CROWN_LOW) / (CROWN_HIGH - CROWN_LOW)
    if t < 0.0 or t > 1.0:
        return 0.0
    if t < CROWN_BROADEST:
        share = 0.55 + 0.45 * math.sqrt(1.0 - ((CROWN_BROADEST - t) / CROWN_BROADEST) ** 2)
    else:
        share = (1.0 - ((t - CROWN_BROADEST) / (1.0 - CROWN_BROADEST)) ** 2.4) ** 0.45
    lumps = 1.0 + 0.13 * math.sin(2.0 * turn + 0.9 + 0.5 * z) + 0.12 * math.sin(3.0 * turn - 1.1 * z) + 0.06 * math.sin(
        5.0 * turn + 1.7 * z)
    return CROWN_REACH * share * lumps


def crown_share(place, axis):
    """Nought in the crown's middle and one at its edge."""
    out = place - axis(place.z)
    reach = reach_of(place.z, math.atan2(out.y, out.x))
    return math.hypot(out.x, out.y) / reach if reach > 0.0 else 9.0


def grow_wood():
    rng = random.Random(7)
    wood = Wood()

    def shoot(start, way, long, bend, rise):
        """Wood that grows on: bend(share) is added to its way at each step."""
        node, chain = start, []
        drift = Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 0.6))) * 0.05
        for index in range(round(long / STEP)):
            drift = drift * 0.75 + Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 0.6))) * rise
            way = unit(way + drift + bend(index * STEP / long))
            node = wood.add(wood.at[node] + way * STEP, node)
            chain.append(node)
        return chain

    # The trunk leans and comes back, forks, and the two go on, the one more upright and longer.
    root = wood.add(Vector((0.0, 0.0, FOOT)), -1)
    trunk = [root]
    while wood.at[trunk[-1]].z < FORK:
        z = max(0.0, wood.at[trunk[-1]].z)
        way = Vector((0.13 * math.sin(1.25 * z + 0.3), 0.10 * math.sin(0.95 * z + 2.0), 1.0))
        trunk.append(wood.add(wood.at[trunk[-1]] + unit(way) * STEP, trunk[-1]))
    fork = trunk[-1]
    leaders = [shoot(fork, unit(Vector((-0.26, 0.10, 1.0))), 5.6, lambda t: Vector((0.030, -0.01, 0.10)), 0.030),
               shoot(fork, unit(Vector((0.62, -0.30, 1.0))), 4.5, lambda t: Vector((-0.020, 0.01, 0.13)), 0.030)]

    def axis(z):
        below = [wood.at[n] for n in trunk + leaders[0] if wood.at[n].z <= max(z, 0.0)]
        return below[-1] * 0.75 if below else Vector()

    # The limbs, up the trunk and then up both leaders.
    limbs, turn = [], 0.6
    stations = [(trunk, z) for z in (2.05, 2.55, 2.85, 3.35, 3.7, 4.1)]
    stations += [(leaders[0], z) for z in (4.95, 5.5, 6.0, 6.6, 7.2, 7.9, 8.6)]
    stations += [(leaders[1], z) for z in (5.1, 5.7, 6.3, 7.0, 7.7)]
    for chain, z in stations:
        start = min(chain, key=lambda n: abs(wood.at[n].z - z))
        turn += GOLDEN + rng.uniform(-0.45, 0.45)
        here = turn
        if chain is not trunk:
            # A leader's limbs keep off the other leader.
            away = wood.at[start] - (wood.at[leaders[0][8]] + wood.at[leaders[1][8]]) / 2.0
            if Vector((math.cos(here), math.sin(here), 0.0)).dot(Vector((away.x, away.y, 0.0))) < -0.25:
                here += math.pi
        high = (z - CROWN_LOW) / (CROWN_HIGH - CROWN_LOW)
        rises = 0.32 + 1.05 * max(0.0, high) + rng.uniform(-0.12, 0.16)
        way = unit(Vector((math.cos(here), math.sin(here), rises)))
        long = max(0.7, reach_of(min(z + 0.8, 9.6), here) * rng.uniform(0.72, 0.98) * (1.0 - 0.25 * max(0.0, high)))
        # Low ones sink under their own weight and turn up again at their ends.
        sinks = 0.085 * (1.0 - min(1.0, max(0.0, high) * 1.7))
        limbs.append(shoot(start, way, long, lambda t, s=sinks: Vector((0.0, 0.0, -s if t < 0.68 else 0.8 * s + 0.02)), 0.032))

    # The points it grows to: through the crown, most of them near its outside, and none in its hollows.
    points, tries = [], 0
    while len(points) < POINTS and tries < 60000:
        tries += 1
        place = Vector((rng.uniform(-5, 5), rng.uniform(-5, 5), rng.uniform(CROWN_LOW - 0.5, CROWN_HIGH)))
        share = crown_share(place, axis)
        high = (place.z - CROWN_LOW) / (CROWN_HIGH - CROWN_LOW)
        # None hangs low by the trunk, on a long bare shoot.
        if share > 1.0 or (high < 0.2 and share < 0.5) or rng.random() > 0.10 + 0.90 * max(share, high - 0.15) ** 1.6:
            continue
        hollow = math.sin(1.55 * place.x + 0.7 * place.z + 0.4) + math.sin(1.7 * place.y - 0.9 * place.z + 1.1) + math.sin(
            1.35 * place.z + 0.8 * place.x - 0.5 * place.y)
        if hollow < -1.15:
            continue
        if all((place - p).length > APART for p in points):
            points.append(place)

    ends = {limb[-1]: None for limb in limbs + leaders}
    bare = set(trunk[:-1])
    waiting = list(points)
    for _ in range(140):
        if not waiting:
            break
        sources = [n for n in range(len(wood.at)) if n not in bare]
        at, ways = np.array([wood.at[n] for n in sources]), np.array([wood.way[n] for n in sources])
        pulls = {}
        for point in waiting:
            # Wood grows on or to the side: what lies behind it is far, or it would curl back on itself.
            to = np.array(point) - at
            ahead = (to * ways).sum(1) / np.linalg.norm(to, axis=1)
            away = np.linalg.norm(to * (1.0, 1.0, LEVEL), axis=1)
            nearest = sources[int((away * (1.0 + TURNING * (1.0 - ahead) ** 2)).argmin())]
            pulls.setdefault(nearest, []).append(unit(point - wood.at[nearest]))
        for node, pulled in pulls.items():
            way = sum(pulled, Vector()) / len(pulled) + wood.way[node] * 0.85
            way = unit(way + Vector((rng.gauss(0, 0.12), rng.gauss(0, 0.12), rng.gauss(0.03, 0.10))))
            new = wood.add(wood.at[node] + way * STEP, node)
            near = [p for p in waiting if (p - wood.at[new]).length < STEP * 1.6]
            if near:
                ends[new] = None
                waiting = [p for p in waiting if p not in near]
    print(f'  {len(points)} points, {len(waiting)} not reached, {len(wood.at)} pieces of wood')
    assert len(waiting) < 5, 'the crown did not fill'
    return wood, trunk, leaders, limbs, list(ends), axis


def places_on(wood, ends, load, axis, rng):
    """Where the branch parts go: at the ends, large ones low and full ones high, and twigs along the thin wood."""
    places = []

    def put(part, node, way, size):
        place = wood.at[node]
        out = place - axis(place.z)
        out = unit(Vector((out.x, out.y, 0.0)))
        # Leaves face the way the light comes to them: up at the top, and more outwards down the sides.
        up = unit(UP * (0.45 + 0.55 * max(0.0, (place.z - CROWN_LOW) / (CROWN_HIGH - CROWN_LOW))) + out * 0.60
                  + Vector((rng.gauss(0, 0.26), rng.gauss(0, 0.26), 0.0)))
        along = unit(way)
        if abs(along.dot(up)) > 0.80:
            up = unit(up - out * 0.9)
        side = unit(up.cross(along))
        turn = Matrix((along, side, along.cross(side))).transposed()
        places.append((part, node, Matrix.LocRotScale(place, turn.to_quaternion(), Vector((size,) * 3))))

    for node in ends:
        place = wood.at[node]
        out = place - axis(place.z)
        high = (place.z - CROWN_LOW) / (CROWN_HIGH - CROWN_LOW)
        flat = unit(Vector((out.x, out.y, 0.0)))
        # Out and level at the sides, a little down low in the crown, and up at its top.
        way = wood.way[node] * 0.75 + flat * 0.75 * (1.0 - 0.6 * max(0.0, high)) + UP * (1.0 * high - 0.38)
        put(0 if rng.random() < 1.05 - 1.05 * high else 1, node, way, rng.uniform(0.82, 1.18))
    thin = [n for n in range(len(wood.at)) if load[n] < 0.035 * load[0] and n not in ends and wood.at[n].z > CROWN_LOW - 0.2]
    rng.shuffle(thin)
    twigs = []
    for node in thin:
        if len(twigs) == TWIGS:
            break
        if all((wood.at[node] - wood.at[other]).length > TWIGS_APART for other in twigs):
            twigs.append(node)
            side = unit(wood.way[node].cross(UP)) * rng.choice((1, -1))
            put(2, node, wood.way[node] * 0.6 + side + UP * rng.uniform(-0.1, 0.35), rng.uniform(0.8, 1.25))
    return places


def flare(place, out):
    """The trunk's foot spreads into roots, more on some sides than on others."""
    z = max(place.z, -0.3)
    turn = math.atan2(out.y, out.x)
    roots = 0.5 + 0.5 * math.sin(4.0 * turn + 0.8 + 0.7 * math.sin(turn + 0.5))
    spread = 0.95 * math.exp(-(z + 0.10) / 0.17) * (0.18 + 0.82 * roots ** 1.5) + 0.28 * math.exp(-(z + 0.1) / 0.55) * (
        0.5 + 0.5 * roots)
    # Never quite round, further up.
    return 1.0 + min(spread, 1.9) + 0.035 * math.sin(3.0 * turn + 1.9 * z) + 0.03 * math.sin(2.0 * turn - 2.6 * z)


def bark_tint(place, out):
    """Darker and green at the foot and on the side the rain runs down."""
    damp = max(0.0, 1.0 - max(place.z, 0.0) / 1.5) * 0.55 + 0.25 * max(0.0, out.y) * max(0.0, 1.0 - place.z / 6.0)
    under = 0.10 * max(0.0, -out.z)
    return tuple(c * (1.0 - under) for c in (1.0 - 0.52 * damp, 1.0 - 0.34 * damp, 1.0 - 0.60 * damp))


class Tree:
    def __init__(self):
        self.wood, trunk, leaders, limbs, ends, self.axis = grow_wood()
        wood = self.wood
        children = [[] for _ in wood.at]
        self.load = [0.0] * len(wood.at)
        ending = set(ends)
        for node in range(len(wood.at) - 1, 0, -1):
            self.load[node] += STEP + (BRANCH_LOAD if node in ending else 0.0)
            self.load[wood.parent[node]] += self.load[node]
            children[wood.parent[node]].append(node)
        for around in children:
            around.sort(key=lambda n: (-self.load[n], n))
        # A growth's corners are eased, each point towards the middle of its neighbours.
        for _ in range(3):
            eased = [place.copy() for place in wood.at]
            for node in range(2, len(wood.at)):
                if children[node]:
                    middle = (wood.at[wood.parent[node]] + wood.at[children[node][0]]) / 2.0
                    eased[node] = wood.at[node].lerp(middle, 0.45)
            wood.at = eased
        wood.way = [unit(wood.at[n] - wood.at[p]) if p >= 0 else UP.copy() for n, p in enumerate(wood.parent)]
        whole = self.load[0]
        self.radius = [max(THINNEST, TRUNK_RADIUS * (load / whole) ** LOAD_POWER) for load in self.load]
        self.skeleton(trunk, leaders, limbs)
        self.places = places_on(wood, ends, self.load, self.axis, random.Random(9))
        self.children = children

    def skeleton(self, trunk, leaders, limbs):
        """Bones: the trunk's two, each leader's, and the heaviest limbs'. Each a name, a parent, a head and a tail,
        and for each piece of wood the bone that holds it and how much."""
        wood = self.wood
        half = len(trunk) // 2
        chains = [('trunk', -1, trunk[:half + 1]), ('trunk-top', 0, trunk[half:]), ('leader-a', 1, [trunk[-1]] + leaders[0]),
                  ('leader-b', 1, [trunk[-1]] + leaders[1])]
        heavy = sorted(limbs, key=lambda limb: -self.load[limb[0]])[:LIMB_BONES]
        owner = {node: bone for bone, (_, _, chain) in enumerate(chains) for node in chain[1:]}
        owner[0] = 0
        for limb in limbs:
            if limb in heavy:
                start = wood.parent[limb[0]]
                owner.update({node: len(chains) for node in limb})
                chains.append((f'limb-{len(chains) - 3}', owner[start], [start] + limb))
        self.bones = [(name, parent, wood.at[chain[0]].copy(), wood.at[chain[-1]].copy()) for name, parent, chain in chains]
        along = [0.0] * len(wood.at)
        self.holds = []
        for node, parent in enumerate(wood.parent):
            if node not in owner:
                owner[node] = owner[parent]
            bone = owner[node]
            along[node] = 0.0 if parent < 0 or owner[parent] != bone else along[parent] + STEP
            before = self.bones[bone][1]
            share = min(1.0, (along[node] + STEP) / BONE_FADE) if before >= 0 else 1.0
            self.holds.append(((bone, share), (before, 1.0 - share)) if share < 1.0 else ((bone, 1.0),))
        self.owner = owner

    def trunk(self, level):
        wood, shape = self.wood, Shape()
        starts = [(0, None)]
        while starts:
            node, stem_of = starts.pop()
            chain = [node]
            while self.children[chain[-1]]:
                first, *others = self.children[chain[-1]]
                starts += [(other, chain[-1]) for other in others]
                chain.append(first)
            spine, radii, holds = ([source[n] for n in chain] for source in (wood.at, self.radius, self.holds))
            if stem_of is not None:
                # It starts inside what bears it, broader where it comes out: the collar.
                thick = self.radius[stem_of]
                spine = [wood.at[stem_of]] + spine
                radii = [min(thick * 0.9, radii[0] * 1.55)] + [min(thick * 0.9, radii[0] * 1.18)] + radii[1:]
                holds = [self.holds[stem_of]] + holds
            if radii[0] >= WOOD_LEAST[level]:
                shape.tube(spine, radii, level, bark_tint, holds, flare if stem_of is None else None)
        return shape


# ---- The files ---------------------------------------------------------------------------------------------

def export(name, objects):
    bpy.ops.object.select_all(action='DESELECT')
    for each in objects:
        each.select_set(True)
    path = os.path.join(ASSETS, 'models', 'trees', f'{name}.glb')
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', export_yup=True, export_animations=False,
                              use_selection=True, export_vertex_color='ACTIVE', export_all_influences=False)


def engine(matrix):
    """A place in the engine's axes, its Y up: where, its turn about X, then Y, then Z, and its size."""
    axes = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))
    where, turn, size = (axes @ matrix @ axes.inverted()).decompose()
    m = turn.to_matrix()
    return where, (math.atan2(-m[1][2], m[2][2]), math.asin(max(-1.0, min(1.0, m[0][2]))), math.atan2(-m[0][1], m[0][0])), size


def numbers(values, places=4):
    # Adding nought makes a negative nought plain.
    return '[' + ', '.join(f'{round(v, places) + 0.0:g}' for v in values) + ']'


def write_group(tree):
    """The scene's group: an entity at each bone's head, and each branch under its bone's."""
    lines = ['# A beech of parts (scripts/make-tree-models.py makes this file; docs/trees.md): its trunk, an entity at the',
             "# head of each of the trunk's bones, and the branches that hang from it.", 'version: 3', 'entities:',
             '  - id: beech', '    mesh:', '      model: models/trees/beech-trunk.glb']
    for name, _, head, _ in tree.bones:
        lines += [f'  - id: {name}', '    parent: beech', '    transform:',
                  f'      translation: {numbers(engine(Matrix.Translation(head))[0])}']
    for index, (part, node, matrix) in enumerate(tree.places):
        name, _, head, _ = tree.bones[tree.owner[node]]
        where, turn, size = engine(Matrix.Translation(-head) @ matrix)
        lines += [f'  - id: branch-{index}', f'    parent: {name}', '    transform:', f'      translation: {numbers(where)}',
                  f'      rotation: {numbers(turn)}', f'      scale: {numbers(size)}', '    mesh:',
                  f'      model: models/trees/{PARTS[part][0]}.glb']
    path = os.path.join(ASSETS, 'groups', 'trees', 'beech.yaml')
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8') as file:
        file.write('\n'.join(lines) + '\n')


def make_tree():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    tree = Tree()

    bones = bpy.data.armatures.new('beech-bones')
    rig = bpy.data.objects.new('beech', bones)
    scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='EDIT')
    for name, parent, head, tail in tree.bones:
        bone = bones.edit_bones.new(name)
        bone.head, bone.tail = head, tail
        if parent >= 0:
            bone.parent = bones.edit_bones[tree.bones[parent][0]]
    bpy.ops.object.mode_set(mode='OBJECT')

    counts = {}
    trunks = []
    for level in range(len(WOOD_LEVELS)):
        shape = tree.trunk(level)
        trunk = object_of(f'beech-trunk_lod{level}', shape)
        scene.collection.objects.link(trunk)
        for name, *_ in tree.bones:
            trunk.vertex_groups.new(name=name)
        for corner, hold in enumerate(shape.holds):
            for bone, share in hold:
                trunk.vertex_groups[bone].add([corner], share, 'REPLACE')
        trunk.parent = rig
        trunk.modifiers.new('bones', 'ARMATURE').object = rig
        trunks.append(trunk)
    counts['beech-trunk'] = [trunks, 1]
    parts = bpy.data.collections.new('parts')
    scene.collection.children.link(parts)
    for index, (name, how) in enumerate(PARTS):
        objects = [object_of(f'{name}_lod{level}', shape) for level, shape in enumerate(branch(*how))]
        for each in objects:
            parts.objects.link(each)
        counts[name] = [objects, sum(1 for part, *_ in tree.places if part == index)]

    whole, merged = 0, 0
    for name, (objects, times) in counts.items():
        triangles = [len(each.data.polygons) for each in objects]
        corners = len(objects[0].data.vertices)
        whole += times * triangles[0]
        merged += times * corners
        print(f'{name}: {times} placed, triangles {triangles}, {corners} vertices at the finest')
        assert all(finer > coarser for finer, coarser in zip(triangles, triangles[1:])), name + ': a level is no coarser'
    print(f'The tree: {len(tree.places)} places, {len(tree.bones)} bones, {whole} triangles at its finest, {merged} vertices if merged')
    # What the card asks of it (docs/kanban, J173), before a file is written: the models and the places go together.
    assert 150000 <= whole <= 650000 and 8 <= len(tree.bones) <= 16
    for name, (objects, _) in counts.items():
        export(name, ([rig] if name == 'beech-trunk' else []) + objects)
    write_group(tree)

    # To look at and edit: the tree whole, each branch an instance hung from its bone.
    placed = bpy.data.collections.new('branches')
    scene.collection.children.link(placed)
    for index, (part, node, matrix) in enumerate(tree.places):
        mesh = counts[PARTS[part][0]][0][0].data
        each = bpy.data.objects.new(f'branch-{index}', mesh)
        placed.objects.link(each)
        each.parent, each.parent_type, each.parent_bone = rig, 'BONE', tree.bones[tree.owner[node]][0]
        bpy.context.view_layer.update()
        each.matrix_world = matrix
    for trunk in trunks[1:]:
        trunk.hide_set(True)
        trunk.hide_render = True
    bpy.context.view_layer.layer_collection.children['parts'].exclude = True
    blend = os.path.join(ROOT, 'build', 'trees', 'beech.blend')
    bpy.context.preferences.filepaths.save_version = 0
    os.makedirs(os.path.dirname(blend), exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(blend), compress=True)


# ---- The textures ------------------------------------------------------------------------------------------

def make_textures(out):
    # The ground's own way of making and encoding an image serves these.
    spec = importlib.util.spec_from_file_location('ground', os.path.join(ROOT, 'scripts', 'make-ground-materials.py'))
    ground = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ground)
    ground.FOLDER = os.path.join(ASSETS, 'textures', 'trees')
    ground.DEPTH.update({BARK: 0.004, LEAF: 0.0012})
    ground.ALBEDO.update({BARK: (0.12, 0.26), LEAF: (0.06, 0.16)})
    rgb, mix, smooth, noise = ground.rgb, ground.mix, ground.smooth, ground.noise

    def finish(name, colour, heights, roughness, metres, reach):
        size = heights.shape[0]
        heights = heights - np.percentile(heights, 99.7)
        normals = ground.halved(ground.normals_of(heights, metres / size))
        ground.finish(name, ground.halved(colour), ground.halved(heights),
                      normals / np.linalg.norm(normals, axis=-1, keepdims=True), ground.halved(roughness),
                      metres * 2 / size, reach, out)

    # Bark, smooth and grey: fine folds round it, dashes of cork in rows, and lichen in pale and dark patches.
    rng, size, metres = np.random.default_rng(31), 2048, BARK_TILE
    def field(short, long, slope=1.0, stretch=1.0):
        # The long way of it round the trunk, which is along the image.
        return noise(rng, metres, short, long, slope, size, stretch).T
    folds, broad, fine = field(0.003, 0.03, 1.0, 5.0), field(0.03, 0.4, 1.2, 1.5), field(0.0012, 0.012, 0.7)
    dash = smooth(2.1, 3.0, field(0.0025, 0.012, 0.4, 4.0))
    heights = 0.00042 * folds + 0.0007 * broad + 0.00010 * fine + 0.0010 * dash
    crack = smooth(0.10, 0.0, np.abs(field(0.004, 0.05, 1.0, 3.0))) * smooth(0.6, 1.8, field(0.04, 0.3))
    heights -= 0.0011 * crack
    colour = rgb(0.215, 0.205, 0.178) * np.exp(0.13 * broad + 0.07 * folds + 0.08 * fine)[..., None]
    pale = smooth(0.55, 1.0, field(0.012, 0.16, 1.3) + 0.35 * fine)
    colour = mix(colour, rgb(0.33, 0.345, 0.29) * np.exp(0.10 * fine)[..., None], 0.75 * pale)
    dark = smooth(0.8, 1.5, field(0.010, 0.12, 1.2) + 0.30 * fine)
    colour = mix(colour, rgb(0.088, 0.092, 0.068) * np.exp(0.15 * fine)[..., None], 0.60 * dark)
    colour = mix(colour, rgb(0.30, 0.25, 0.19), 0.45 * dash)
    colour = mix(colour, rgb(0.06, 0.055, 0.045), 0.65 * crack)
    finish(BARK, colour, heights, 0.80 + 0.05 * fine + 0.06 * pale, metres, 0.01)

    # Leaves' surfaces, a cell each and no outline, which is the leaf's triangles': a pale rib, its veins, straight and
    # side by side as a beech's are, and the blade raised between them.
    rng, size = np.random.default_rng(32), 1024
    metres = LEAF_CELLS * LEAF_LONG / 0.84
    grain, soft = noise(rng, metres, 0.0006, 0.006, 0.6, size), noise(rng, metres, 0.004, 0.05, 1.0, size)
    at = (np.arange(size, dtype=np.float32) + 0.5) * LEAF_CELLS / size
    x, y = (at % 1.0)[None, :], np.abs(at % 1.0 - 0.5)[:, None]
    tone = rng.normal(0.0, 1.0, (LEAF_CELLS, LEAF_CELLS, 2)).astype(np.float32)
    own = tone[np.floor(at).astype(int)][:, np.floor(at).astype(int)]
    rib = np.exp(-(y / (0.014 + 0.012 * (1.0 - x))) ** 2)
    veins = 0.5 + 0.5 * np.cos(2.0 * np.pi * (8.0 * (x - 0.72 * y) + 0.25))
    vein = smooth(0.90, 1.0, veins) * (1.0 - rib)
    colour = rgb(0.074, 0.126, 0.018) * np.exp(0.10 * own[..., :1] + 0.06 * soft[..., None] + 0.05 * grain[..., None])
    colour = mix(colour, rgb(0.120, 0.156, 0.022), np.clip(0.25 + 0.22 * own[..., 1], 0.0, 0.7))
    colour = mix(colour, rgb(0.15, 0.20, 0.065), np.clip(0.75 * rib + 0.50 * vein, 0.0, 1.0))
    heights = 0.00045 * (1.0 - veins) - 0.0008 * rib + 0.00003 * grain
    finish(LEAF, colour, heights, 0.60 + 0.04 * grain + 0.10 * np.maximum(rib, vein), metres, 0.003)


if __name__ == '__main__':
    wanted = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else ['textures', 'tree']
    if 'textures' in wanted:
        with tempfile.TemporaryDirectory() as scratch:
            make_textures(scratch)
    if 'tree' in wanted:
        make_tree()
