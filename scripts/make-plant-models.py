# Rebuilds the plants of the ground sample's hills, in source/samples/ground/assets/models/plants, with Blender,
# headless, no window:
#
#   blender -b --factory-startup --python scripts/make-plant-models.py
#
# Each stands at its origin by its root, in metres, and is solid triangles, not cards (docs/terrain.md, "Plants").
# Each has levels of detail, nodes named _lod0 and on: the same blades and leaves of fewer triangles, and then
# fewer and broader ones. Its normals lean up and out from its middle, as a ball's do, so that light falls on
# a field of them as on a soft surface and not on each blade by itself. Materials are the sample's, by name.
# The seeds are fixed: the same script makes the same files.
import math
import os
import random
import bpy
from mathutils import Vector

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'source', 'samples', 'ground', 'assets', 'models',
                   'plants')
UP = Vector((0.0, 0.0, 1.0))

# How much of a normal is the way out from the plant's middle and up, the rest its own surface's.
ROUND = 0.75


class Shape:
    """Triangles of one material, with a normal a corner."""

    def __init__(self, round_=ROUND):
        self.places, self.normals, self.faces, self.round = [], [], [], round_

    def corner(self, place, normal, middle):
        out = place - middle
        ball = (Vector((out.x, out.y, 0.0)) * 2.0 + UP).normalized()
        if normal.dot(ball) < 0.0:
            normal = -normal
        self.places.append(place)
        self.normals.append((normal * (1.0 - self.round) + ball * self.round).normalized())
        return len(self.places) - 1

    def ribbon(self, spine, widths, across, middle):
        """A blade along a spine, as broad as widths say, ending in a point where the last is nought."""
        last = None
        for index, (place, width) in enumerate(zip(spine, widths)):
            along = spine[min(index + 1, len(spine) - 1)] - spine[max(index - 1, 0)]
            normal = across.cross(along).normalized()
            if width <= 0.0:
                here = [self.corner(place, normal, middle)]
            else:
                here = [self.corner(place - across * width / 2.0, normal, middle),
                        self.corner(place + across * width / 2.0, normal, middle)]
            if last is not None:
                if len(here) == 2:
                    self.faces += [(last[0], last[1], here[1]), (last[0], here[1], here[0])]
                else:
                    self.faces.append((last[0], last[1], here[0]))
            last = here

    def leaf(self, foot, tip, across, width, middle, fold=0.0, sides=((0.6, 0.5),), curl=0.0):
        """A leaf or a petal in two halves, folded up from its rib by so much of its width, whose tip curls down by so much
        of its length. sides is its half width at shares of the way along."""
        along = tip - foot
        up = across.cross(along).normalized()
        up = up if up.z >= 0.0 else -up

        def place(share, by):
            return (foot + along * share - UP * along.length * curl * share * share + across * width * by +
                    up * width * fold * abs(by))

        for way in (-1.0, 1.0):
            normal = (up - across * way * fold).normalized()
            corners = [self.corner(place(share, way * by), normal, middle)
                       for share, by in ((0.0, 0.0), *sides, (1.0, 0.0))]
            self.faces += [(corners[0], corners[index], corners[index + 1]) for index in range(1, len(corners) - 1)]


# The sides of a leaf with a blunt end, and of one that is broad near its foot and tapers.
BLUNT = ((0.6, 0.5), (0.93, 0.28))
TAPERED = ((0.22, 0.5), (0.6, 0.36))


def ways(turn):
    """The way out at a turn, and the way across it."""
    return Vector((math.cos(turn), math.sin(turn), 0.0)), Vector((-math.sin(turn), math.cos(turn), 0.0))


def blade(shape, root, turn, height, reach, width, segments, middle=Vector(), droop=1.0):
    """A blade of grass or a leaf: up from its root and over, by a parabola."""
    way = Vector((math.cos(turn), math.sin(turn), 0.0))
    across = Vector((-way.y, way.x, 0.0))
    spine, widths = [], []
    for index in range(segments + 1):
        at = index / segments
        spine.append(root + way * reach * at * at + UP * height * (at if droop == 0.0 else at * (1.0 + 0.35 * droop *
                                                                                              (1.0 - at))))
        widths.append(width * (1.0 - at) ** 0.6 if index else width * 0.8)
    shape.ribbon(spine, widths, across, middle)


def export(name, levels):
    """levels: for each, its shapes by material."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    for level, shapes in enumerate(levels):
        mesh = bpy.data.meshes.new(f'{name}_lod{level}')
        places, normals, faces, slots = [], [], [], []
        for slot, (material, shape) in enumerate(shapes.items()):
            mesh.materials.append(bpy.data.materials.get(material) or bpy.data.materials.new(material))
            faces += [tuple(corner + len(places) for corner in face) for face in shape.faces]
            slots += [slot] * len(shape.faces)
            places += shape.places
            normals += shape.normals
        mesh.from_pydata(places, [], faces)
        mesh.polygons.foreach_set('material_index', slots)
        mesh.polygons.foreach_set('use_smooth', [True] * len(faces))
        mesh.normals_split_custom_set_from_vertices(normals)
        bpy.context.scene.collection.objects.link(bpy.data.objects.new(f'{name}_lod{level}', mesh))
        print(f'{name} level {level}: {len(faces)} triangles')
    os.makedirs(OUT, exist_ok=True)
    bpy.ops.export_scene.gltf(
        filepath=os.path.join(OUT, f'{name}.glb'), export_format='GLB', export_yup=True, export_animations=False)


def seeded(blades, heads, root, turn, height, reach, segments, broad, crossed):
    """A thin stem that nods, crossed by another so as to be seen from every side or not, and the head of seeds at its
    end: two crossed spindles."""
    way = Vector((math.cos(turn), math.sin(turn), 0.0))
    across = Vector((-way.y, way.x, 0.0))
    spine = [root + way * reach * at * at + UP * height * at for at in (index / segments for index in range(segments + 1))]
    blades.ribbon(spine, [0.006 * broad] * (segments + 1), across, Vector())
    if crossed:
        blades.ribbon(spine, [0.006 * broad] * (segments + 1), way, Vector())
    along = (spine[-1] - spine[-2]).normalized()
    foot = spine[-1] - along * HEAD * 0.2
    places = [foot, foot + along * HEAD * 0.35, foot + along * HEAD + way * HEAD * 0.15]
    for side in (across, across.cross(along).normalized())[:2 if segments > 1 else 1]:
        heads.ribbon(places, [0.003 * broad, 0.008 * broad, 0.0], side, Vector())


# The length of a head of seeds.
HEAD = 0.14


def broken(shape, root, turn, height, width):
    """A blade that has snapped part of the way up, its end hung over."""
    way, across = ways(turn)
    fold = root + UP * height * 0.62 + way * height * 0.06
    shape.ribbon([root, fold, fold + way * height * 0.34 - UP * height * 0.22], [width, width, 0.0], across, Vector())


def tuft(name, seed, count, spread, height, reach, width, droop=1.0, heads=0, near=3, leaf='grass-blade', crossed=False,
         edge=0.35, snapped=0):
    """A clump of grass: each level's blades are the same ones, the last two's fewer of them and broader. The first of them
    are stems with heads of seeds. Those at its edge are shorter by a share, and so many of its blades are broken."""
    levels = []
    for segments, every, broad in ((near, 1, 1.0), (2, 1, 1.25), (1, 2, 2.4), (1, 5, 5.0)):
        rng = random.Random(seed)
        shape, seeds = Shape(), Shape()
        for index in range(heads):
            turn = index * 2.39996 + rng.uniform(-0.5, 0.5)
            root = Vector((math.cos(turn), math.sin(turn), 0.0)) * spread * 0.4
            tall, over = height * rng.uniform(1.05, 1.3), reach * rng.uniform(0.3, 0.7)
            if index % min(every, 2) == 0:
                seeded(shape, seeds, root, turn, tall, over, min(segments, 3), min(broad, 2.0), crossed)
        for index in range(count):
            # Turned on by the golden angle, so that no side of it is bare.
            turn = index * 2.39996 + rng.uniform(-0.5, 0.5)
            out = spread * math.sqrt((index + 0.5) / count)
            root = Vector((math.cos(turn) * out, math.sin(turn) * out, 0.0))
            # The middle ones stand tallest.
            tall = height * rng.uniform(0.6, 1.0) * (1.0 - edge * out / spread)
            over = reach * rng.uniform(0.4, 1.0) * (0.4 + 0.6 * out / spread)
            facing = turn + rng.uniform(-0.9, 0.9)
            if index % every == 0:
                wide = width * rng.uniform(0.8, 1.2) * broad
                if index * snapped % count < snapped:
                    broken(shape, root, facing, tall, wide)
                else:
                    blade(shape, root, facing, tall, over, wide, segments, droop=droop)
        levels.append({leaf: shape, 'grass-seed': seeds} if heads else {leaf: shape})
    export(name, levels)


tuft('grass-tuft', 1, 16, 0.12, 0.26, 0.15, 0.012)
tuft('grass-spread', 2, 14, 0.16, 0.18, 0.20, 0.013)
tuft('long-grass', 3, 20, 0.16, 0.62, 0.40, 0.012, droop=2.6, near=5)
tuft('long-grass-seeds', 4, 14, 0.14, 0.58, 0.36, 0.012, droop=2.4, heads=5, near=5, crossed=True)
tuft('long-grass-young', 19, 13, 0.13, 0.36, 0.22, 0.011, droop=1.6, near=4, edge=0.55)
tuft('long-grass-sparse', 20, 7, 0.10, 0.78, 0.42, 0.011, droop=2.0, heads=3, near=5, crossed=True)


def stem(shape, root, top, width, segments, turn):
    """A stalk that goes up from its root and leans over to its top."""
    lean = top - root
    spine = [root + Vector((lean.x * at * at, lean.y * at * at, lean.z * at))
             for at in (index / segments for index in range(segments + 1))]
    shape.ribbon(spine, [width] * (segments + 1), ways(turn)[1], Vector())


def clover(name, seed, count, spread, height, flowers):
    """Leaves of three on stalks, and white heads over them."""
    levels = []
    for every, broad, fine in ((1, 1.0, True), (1, 1.05, False), (3, 1.8, False), (6, 2.6, False)):
        rng = random.Random(seed)
        leaves, stalks, heads = Shape(), Shape(), Shape()
        for index in range(count):
            turn = index * 2.39996 + rng.uniform(-0.4, 0.4)
            out = spread * math.sqrt((index + 0.5) / count)
            way = ways(turn)[0]
            top = way * out + UP * height * rng.uniform(0.6, 1.0) * (1.0 - 0.3 * out / spread)
            length, first = rng.uniform(0.020, 0.028) * broad, rng.uniform(0.0, 2.0)
            if index % every:
                continue
            if every == 1:
                stem(stalks, way * out * 0.6, top, 0.0025, 1, turn)
            for third in range(3):
                over, across = ways(first + third * math.tau / 3.0)
                leaves.leaf(top, top + (over + UP * 0.15) * length, across, length * 0.95, Vector(), 0.25,
                            BLUNT if fine else BLUNT[:1])
        petals = 6 if fine else 3
        for index in range(flowers):
            way = ways(index * 2.39996 + 1.0)[0]
            top = way * spread * (0.3 + 0.4 * index / flowers) + UP * height * rng.uniform(1.15, 1.4)
            stem(stalks, way * spread * 0.2, top, 0.0025 * broad, 1, index)
            for petal in range(petals):
                over, across = ways(petal * math.tau / petals)
                heads.leaf(top, top + (over * 0.9 + UP * 1.1) * 0.013 * broad, across, 0.016 * broad, top)
        shapes = {'clover-leaf': leaves, 'flower-stem': stalks, 'flower-white': heads}
        levels.append({material: shape for material, shape in shapes.items() if shape.faces})
    export(name, levels)


def fern(name, seed, fronds, length, rise):
    """Fronds up and out from one root and over, of leaflets either side; far off, of a leaf each."""
    levels = []
    for pairs, every, broad in ((13, 1, 1.0), (7, 1, 1.75), (4, 1, 3.0), (0, 1, 0.8)):
        rng = random.Random(seed)
        # Its leaflets are few and large, and each is to be seen by itself.
        leaves, stalks = Shape(0.45), Shape()
        for index in range(fronds):
            way, across = ways(index * math.tau / fronds + rng.uniform(-0.25, 0.25))
            size = rng.uniform(0.75, 1.0)
            out, tall = length * size, rise * size * rng.uniform(0.85, 1.1)

            def at(share):
                return way * out * (0.12 * share + 0.88 * share ** 1.6) + UP * tall * share * (2.1 - 1.35 * share ** 1.5)

            def half(share):
                # How far its leaflets reach, the longest a third of the way along.
                return 0.30 * out * min(1.0, (share - 0.10) / 0.2) * (1.0 - share) ** 0.75

            if index % every:
                continue
            if pairs == 0:
                shares = (0.15, 0.4, 1.0) if every == 1 else (0.1, 1.0)
                widths = (0.6 * half(0.35), 1.5 * half(0.4), 0.0) if every == 1 else (1.2 * half(0.35), 0.0)
                leaves.ribbon([at(share) for share in shares], [width * broad for width in widths], across, Vector())
                continue
            stalks.ribbon([at(step / 4.0) for step in range(5)], [0.010, 0.009, 0.007, 0.005, 0.0], across, Vector())
            for pair in range(pairs):
                share = 0.16 + 0.80 * pair / pairs
                foot, on = at(share), (at(share + 0.02) - at(share)).normalized()
                reach = half(share)
                for side in (-1.0, 1.0):
                    tip = foot + (across * side + on * 0.45).normalized() * reach - UP * reach * 0.18
                    leaves.leaf(foot, tip, on, 0.070 * out * broad, Vector(), 0.7, TAPERED if pairs > 7 else TAPERED[:1],
                                0.25)
        levels.append({'fern-leaf': leaves, 'fern-stalk': stalks} if stalks.faces else {'fern-leaf': leaves})
    export(name, levels)


def flower(name, seed, stems, spread, height, petals, colour, size, cup, heart):
    """Flowers on stems out of a few leaves: petals of a colour, held up by so much of their length, and a heart of
    another."""
    levels = []
    # Its stems are broader the further off, so as never to be much under a pixel, or the flowers seem to float.
    for fine, ringed, segments, every, broad, stalk in (
            (True, petals, 3, 1, 1.0, 0.005), (False, petals, 2, 1, 1.1, 0.008), (False, 4, 1, 1, 1.3, 0.014),
            (False, 3, 1, 2, 2.0, 0.026)):
        rng = random.Random(seed)
        green, coloured, hearts = Shape(), Shape(), Shape()

        def ring(shape, middle, count, first, from_, to, width):
            # Leaves all round a flower's middle; from_ and to are how far out and how far up they begin and end.
            for index in range(count):
                angle = first + index * math.tau / count
                over = one * math.cos(angle) + two * math.sin(angle)
                shape.leaf(middle + over * from_[0] + face * from_[1], middle + over * to[0] + face * to[1],
                           two * math.cos(angle) - one * math.sin(angle), width, middle - face * size,
                           sides=BLUNT if fine else BLUNT[:1])

        for index in range(stems):
            turn = index * 2.39996 + rng.uniform(-0.4, 0.4)
            way = ways(turn)[0]
            out = spread * math.sqrt((index + 0.5) / stems)
            top = way * out * 1.5 + UP * height * rng.uniform(0.65, 1.0)
            # It looks up and a little out.
            face = (UP + way * rng.uniform(0.2, 0.6)).normalized()
            one = face.cross(Vector((0.0, 1.0, 0.0))).normalized()
            two = face.cross(one)
            across, first = size * rng.uniform(0.85, 1.1) * broad, rng.uniform(0.0, math.tau)
            if index % every:
                continue
            stem(green, way * out * 0.3, top, stalk, segments, turn + 1.2)
            ring(coloured, top, ringed, first, (0.0, 0.0), (across, across * cup),
                 across * (2.3 * math.tan(math.pi / ringed) if ringed > 4 else 1.5))
            if segments > 1:
                ring(hearts, top, 5 if fine else 3, 0.0, (0.0, size * 0.25), (size * 0.33, size * 0.12), size * 0.5)
        for index in range(0, stems * 3, 1 if segments > 1 else 3):
            blade(green, Vector(), index * 2.39996, height * rng.uniform(0.2, 0.4), height * rng.uniform(0.2, 0.35),
                  0.016 * broad, min(segments, 2))
        shapes = {'flower-stem': green, colour: coloured, heart: hearts}
        levels.append({material: shape for material, shape in shapes.items() if shape.faces})
    export(name, levels)


def shrub(name, seed, twigs, each, spread, height):
    """A low dome of twigs with leaves all along them."""
    levels = []
    for every, broad, segments in ((1, 1.0, 3), (2, 1.5, 2), (6, 2.7, 1), (18, 5.0, 0)):
        rng = random.Random(seed)
        leaves, wood = Shape(), Shape()
        for index in range(twigs):
            turn = index * 2.39996 + rng.uniform(-0.3, 0.3)
            out = math.sqrt((index + 0.5) / twigs)
            top = (ways(turn)[0] * spread * out * rng.uniform(0.8, 1.05) +
                   UP * height * (1.0 - 0.6 * out * out) * rng.uniform(0.85, 1.1))
            if segments:
                stem(wood, Vector(), top, 0.009, segments, turn)
            for leaf in range(each):
                share = 1.0 - 0.75 * (leaf / each) ** 1.2
                foot = Vector((top.x * share * share, top.y * share * share, top.z * share))
                over, across = ways(turn + leaf * 2.39996 + rng.uniform(-0.4, 0.4))
                size, rise = rng.uniform(0.045, 0.065) * broad, rng.uniform(0.1, 0.9)
                if (index * each + leaf) % every == 0:
                    leaves.leaf(foot, foot + (over + UP * rise).normalized() * size, across, size * 0.55,
                                UP * height * 0.35, 0.2)
        levels.append({'shrub-leaf': leaves, 'shrub-wood': wood} if segments else {'shrub-leaf': leaves})
    export(name, levels)


clover('clover', 5, 18, 0.13, 0.10, 0)
clover('clover-flowers', 6, 16, 0.13, 0.10, 3)
fern('fern', 7, 9, 0.55, 0.42)
flower('poppy', 8, 4, 0.07, 0.42, 5, 'flower-red', 0.036, 0.8, 'flower-dark')
flower('daisy', 9, 5, 0.09, 0.30, 11, 'flower-white', 0.026, 0.12, 'flower-yellow')
shrub('shrub', 10, 15, 14, 0.38, 0.50)
tuft('reed', 11, 15, 0.15, 1.35, 0.42, 0.022, droop=1.6, heads=4, near=5, crossed=True, edge=0.55)
tuft('reed-young', 13, 11, 0.13, 0.85, 0.24, 0.018, droop=1.0, near=4, edge=0.6)
tuft('reed-sparse', 14, 6, 0.10, 1.60, 0.34, 0.020, droop=1.0, heads=3, near=5, crossed=True)
tuft('reed-broken', 15, 11, 0.16, 1.15, 0.46, 0.022, droop=1.6, heads=1, near=5, crossed=True, edge=0.5, snapped=5)
tuft('water-weed', 12, 16, 0.16, 0.70, 0.40, 0.040, droop=1.2, near=5, leaf='water-weed', edge=0.6)
tuft('water-weed-young', 16, 9, 0.13, 0.36, 0.26, 0.034, droop=1.0, near=4, leaf='water-weed', edge=0.6)
tuft('water-weed-sparse', 17, 6, 0.12, 0.90, 0.34, 0.036, droop=0.6, near=5, leaf='water-weed')
tuft('dead-stalks', 18, 9, 0.16, 0.90, 0.22, 0.016, droop=0.3, leaf='dead-stalk', edge=0.5, snapped=4)
