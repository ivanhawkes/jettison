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

    def __init__(self):
        self.places, self.normals, self.faces = [], [], []

    def corner(self, place, normal, middle):
        out = place - middle
        ball = (Vector((out.x, out.y, 0.0)) * 2.0 + UP).normalized()
        if normal.dot(ball) < 0.0:
            normal = -normal
        self.places.append(place)
        self.normals.append((normal * (1.0 - ROUND) + ball * ROUND).normalized())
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


def seeded(blades, heads, root, turn, height, reach, segments, broad):
    """A thin stem that nods, and the head of seeds at its end: two crossed spindles."""
    way = Vector((math.cos(turn), math.sin(turn), 0.0))
    across = Vector((-way.y, way.x, 0.0))
    spine = [root + way * reach * at * at + UP * height * at for at in (index / segments for index in range(segments + 1))]
    blades.ribbon(spine, [0.006 * broad] * (segments + 1), across, Vector())
    along = (spine[-1] - spine[-2]).normalized()
    foot = spine[-1] - along * HEAD * 0.2
    places = [foot, foot + along * HEAD * 0.35, foot + along * HEAD + way * HEAD * 0.15]
    for side in (across, across.cross(along).normalized())[:2 if segments > 1 else 1]:
        heads.ribbon(places, [0.003 * broad, 0.008 * broad, 0.0], side, Vector())


# The length of a head of seeds.
HEAD = 0.14


def tuft(name, seed, count, spread, height, reach, width, droop=1.0, heads=0, near=3):
    """A clump of grass: each level's blades are the same ones, the last two's fewer of them and broader. The first of them
    are stems with heads of seeds."""
    levels = []
    for segments, every, broad in ((near, 1, 1.0), (2, 1, 1.25), (1, 2, 2.4), (1, 5, 5.0)):
        rng = random.Random(seed)
        shape, seeds = Shape(), Shape()
        for index in range(heads):
            turn = index * 2.39996 + rng.uniform(-0.5, 0.5)
            root = Vector((math.cos(turn), math.sin(turn), 0.0)) * spread * 0.4
            tall, over = height * rng.uniform(1.05, 1.3), reach * rng.uniform(0.3, 0.7)
            if index % min(every, 2) == 0:
                seeded(shape, seeds, root, turn, tall, over, min(segments, 3), min(broad, 2.0))
        for index in range(count):
            # Turned on by the golden angle, so that no side of it is bare.
            turn = index * 2.39996 + rng.uniform(-0.5, 0.5)
            out = spread * math.sqrt((index + 0.5) / count)
            root = Vector((math.cos(turn) * out, math.sin(turn) * out, 0.0))
            # The middle ones stand tallest.
            tall = height * rng.uniform(0.6, 1.0) * (1.0 - 0.35 * out / spread)
            over = reach * rng.uniform(0.4, 1.0) * (0.4 + 0.6 * out / spread)
            facing = turn + rng.uniform(-0.9, 0.9)
            if index % every == 0:
                blade(shape, root, facing, tall, over, width * rng.uniform(0.8, 1.2) * broad, segments, droop=droop)
        levels.append({'grass-blade': shape, 'grass-seed': seeds} if heads else {'grass-blade': shape})
    export(name, levels)


tuft('grass-tuft', 1, 16, 0.12, 0.26, 0.15, 0.012)
tuft('grass-spread', 2, 14, 0.16, 0.18, 0.20, 0.013)
tuft('long-grass', 3, 20, 0.16, 0.62, 0.40, 0.012, droop=2.6, near=5)
tuft('long-grass-seeds', 4, 14, 0.14, 0.58, 0.36, 0.012, droop=2.4, heads=5, near=5)
