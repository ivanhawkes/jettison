# Rebuilds what is set into the ground sample's hills, in source/samples/ground/assets/models/landforms, and the holes it
# stands in, terrain/hills/holes, with Blender, headless, no window:
#
#   blender -b --factory-startup --python scripts/make-landforms.py
#
# cave.glb is a cave with a bend in it and a chamber at its end, to turn round in, under the hill's west side;
# boulder-1.glb and boulder-2.glb stand by its mouth. cliff.glb hangs over the foot of the hills on the north side, and runs
# out into them. Each is where two solids meet, as distances from their skins on a grid, made rough by noise and drawn
# round (docs/sample-game.md, "The hills"). Places here are the game's, Y up and in
# metres, from each model's origin, which defs/landforms/hills has. Nothing is random: the same script makes the same
# files.
import os
import struct
import zlib

import bpy
import numpy as np

ASSETS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'source', 'samples', 'ground', 'assets')
HILLS = os.path.join(ASSETS, 'terrain', 'hills')
OUT = os.path.join(ASSETS, 'models', 'landforms')

# hills.terrain.yaml's, a cluster's side in metres, a square each.
LOWEST, HIGHEST, SIDE = -16.0, 49.535, 256

# The grids skins are drawn round on, the cave's and the cliff's, and a boulder's.
STEP, FINE = 0.3, 0.14

# Where the cliff's origin is, at nought and over the line its foot stands on, defs/landforms/hills/cliff.yaml's.
CLIFF = (-72.0, -224.0)

# Its half-length, its top, the heights it leans out between and how far, and how far off the ground it begins to run
# into it, all in metres.
LENGTH, TOP, LEANS, OUT_BY, RUN = 15.0, 12.0, (3.0, 8.5), 6.5, 2.6

# How far the cliff is sunk, for its rim, which lies along the ground, to be under it.
SUNK = 0.03

# Where the cave's origin is, on the ground at the foot of the hill's west side, defs/landforms/hills/cave.yaml's.
CAVE = (-165.0, 25.0)

# The cave's middle line by x and z, from outside its mouth to its chamber's middle, and the chamber's half-width.
WAY = [(-6.0, 0.0), (6.0, 0.0), (13.0, -0.5), (19.0, -3.0), (24.0, -8.0), (27.5, -15.0)]
CHAMBER = 6.5

# Its half-width, its height over the floor, the floor's own, and how thick its rock is, which is what stands out of
# the hill round its mouth.
HALF, HIGH, FLOOR, THICK = 3.1, 4.6, 0.42, 1.4

# The rocks its mouth stands among: the middle and the half-widths of each.
ROCKS = [((2.0, 1.4, -5.6), (3.4, 4.2, 2.7)), ((2.4, 1.0, 5.6), (3.4, 3.3, 2.6)), ((3.4, 5.9, -0.9), (3.4, 2.0, 5.0)),
         ((6.6, 6.6, 3.4), (3.8, 2.5, 3.6)), ((6.2, 5.6, -5.4), (3.6, 2.6, 2.6)), ((0.6, 0.2, 8.8), (1.6, 1.5, 1.9))]


def noise(places, size, seed):
    """Smooth noise from -1 to 1, a value every size metres."""
    at = places / size
    cell = np.floor(at).astype(np.int64)
    part = at - cell
    part = part * part * (3.0 - 2.0 * part)
    total = np.zeros(places.shape[:-1])
    for corner in np.ndindex(2, 2, 2):
        x, y, z = (cell[..., axis] + corner[axis] for axis in range(3))
        mixed = (x * 73856093) ^ (y * 19349663) ^ (z * 83492791) ^ (seed * 2654435761)
        mixed = (mixed ^ (mixed >> 13)) * 1274126177 & 0xFFFFFFFF
        value = ((mixed ^ (mixed >> 16)) & 0xFFFF) / 32767.5 - 1.0
        for axis in range(3):
            value = value * (part[..., axis] if corner[axis] else 1.0 - part[..., axis])
        total += value
    return total


def rough(places, seed):
    """Blocks of rock, the greatest three metres across."""
    return 0.5 * noise(places, 3.0, seed) + 0.3 * noise(places, 1.3, seed + 1) + 0.14 * noise(places, 0.6, seed + 2)


def stone(places, middle, sides, seed):
    """A block of rock with flat faces, some knocked off nearer its middle than others."""
    count = 17
    draw = np.random.Generator(np.random.PCG64(seed)).uniform(size=(count, 2))
    up = 1.0 - 2.0 * (np.arange(count) + draw[:, 0]) / count
    turn = np.arange(count) * 2.399963 + draw[:, 1]
    level = np.sqrt(1.0 - up ** 2)
    ways = np.stack([level * np.cos(turn), up, level * np.sin(turn)], -1)
    reach = np.linalg.norm(ways * sides, axis=-1) * (0.72 + 0.28 * draw[:, 1])
    return np.max((places - middle) @ ways.T - reach, axis=-1)


def skin(low, high, solid, step):
    """What solid, below nought within, has for a surface in that box, as corners, normals and faces of four: a corner
    for each cell of the grid that the surface goes through, at the mean of where it cuts the cell's edges."""
    counts = [int(round((high[axis] - low[axis]) / step)) + 1 for axis in range(3)]
    grid = np.stack(np.meshgrid(*(low[axis] + step * np.arange(counts[axis]) for axis in range(3)), indexing='ij'), -1)
    value = solid(grid)
    cells = tuple(count - 1 for count in counts)
    total, cuts = np.zeros((*cells, 3)), np.zeros(cells, np.int64)
    corners = list(np.ndindex(2, 2, 2))
    at = lambda corner: value[tuple(slice(corner[axis], corner[axis] + cells[axis]) for axis in range(3))]
    for first in corners:
        for axis in range(3):
            if first[axis]:
                continue
            second = tuple(1 if each == axis else first[each] for each in range(3))
            a, b = at(first), at(second)
            cut = (a < 0) != (b < 0)
            share = np.where(cut, a / np.where(cut, a - b, 1.0), 0.0)
            for each in range(3):
                total[..., each] += np.where(cut, first[each] + (share if each == axis else 0.0), 0.0)
            cuts += cut
    has = cuts > 0
    number = np.full(cells, -1)
    number[has] = np.arange(np.count_nonzero(has))
    index = np.argwhere(has)
    places = np.array(low) + step * (index + total[has] / cuts[has][:, None])

    # A face across each edge of the grid that is cut, from the four cells round it.
    faces = []
    for axis in range(3):
        u, v = (axis + 1) % 3, (axis + 2) % 3
        inner = tuple(slice(0 if each == axis else 1, cells[each]) for each in range(3))
        ahead = tuple(slice(1, cells[each] + 1) if each == axis else inner[each] for each in range(3))
        a, b = value[inner] < 0, value[ahead] < 0
        for outward in (True, False):
            for start in np.argwhere(a & ~b if outward else b & ~a):
                cell = start + [0 if each == axis else 1 for each in range(3)]
                ring = []
                for back_u, back_v in ((1, 1), (0, 1), (0, 0), (1, 0)):
                    beside = cell.copy()
                    beside[u] -= back_u
                    beside[v] -= back_v
                    ring.append(number[tuple(beside)])
                faces.append(ring if outward else ring[::-1])
    faces = np.array(faces)

    # The way the distance grows, over the grid's own step.
    normals = np.stack(
        [solid(places + step / 2 * np.eye(3)[axis]) - solid(places - step / 2 * np.eye(3)[axis]) for axis in range(3)],
        -1)
    return places, normals / np.linalg.norm(normals, axis=-1, keepdims=True), faces


def along(places):
    """How far each place is from the cave's middle line by x and z, less what the chamber is wider."""
    points = np.array(WAY)
    nearest = np.full(places.shape[:-1], np.inf)
    for a, b in zip(points, points[1:]):
        way = b - a
        share = np.clip(((places[..., [0, 2]] - a) @ way) / (way @ way), 0.0, 1.0)
        nearest = np.minimum(nearest, np.linalg.norm(places[..., [0, 2]] - a - share[..., None] * way, axis=-1))
    end = np.linalg.norm(places[..., [0, 2]] - points[-1], axis=-1) - (CHAMBER - HALF)
    return np.minimum(nearest, end)


def tunnel(places, more):
    """The cave's room, below nought within it, made larger by so much: an arch, a little higher where it is wide."""
    across = np.maximum(along(places), 0.0) / (HALF + more)
    up = (places[..., 1] - FLOOR - 1.3) / (HIGH - 1.3 + more)
    return (np.sqrt(across ** 2 + np.where(up > 0, up, up * 0.6) ** 2) - 1.0) * (HALF + more)


def floor(places):
    """The floor's height: over the ground's where the hole begins, for nothing to be seen between them, and from there
    out it dips under it, a wheel's way in."""
    x, z = places[..., 0], places[..., 2]
    outside = ground_at(samples, np.minimum(x, 0.0) + corner[0], z + corner[1]) + 0.1 * np.minimum(x + 1.0, 1.0)
    share = np.clip(x / 3.0, 0.0, 1.0)
    inside = FLOOR + 0.04 * noise(places * [1, 0, 1], 1.1, 40)
    return outside + (inside - outside) * share * share * (3.0 - 2.0 * share)


def room(places):
    return np.maximum(tunnel(places, 0.0) + 0.75 * rough(places, 10), floor(places) - places[..., 1])


def shell(places):
    # Its face leans back as the hill does, though less.
    face = -0.7 + 0.4 * np.maximum(places[..., 1] - FLOOR, 0.0) - places[..., 0]
    walls = np.maximum(tunnel(places, THICK), face)
    for index, (middle, sides) in enumerate(ROCKS):
        walls = np.minimum(walls, stone(places, middle, sides, 30 + index))
    walls = walls + 0.45 * rough(places, 20)
    apron = np.max([
        places[..., 1] - floor(places), floor(places) - 1.0 - places[..., 1], np.abs(places[..., 2]) - HALF - 1.0,
        -1.6 - places[..., 0], places[..., 0] - 2.0], axis=0)
    return np.minimum(walls, apron)


def cave(places):
    return np.maximum(shell(places), -room(places))


def cliff(places):
    """The cliff by itself: its face hangs out as it rises, and falls back to the hills at its ends."""
    x, y, z = places[..., 0], places[..., 1], places[..., 2]
    up = np.clip((y - LEANS[0]) / (LEANS[1] - LEANS[0]), 0.0, 1.0)
    face = OUT_BY * up * up * (3.0 - 2.0 * up) - 6.0 * np.abs(x / LENGTH) ** 3
    ledges = noise(places * [0.12, 1.0, 0.12], 1.1, 75)
    return np.max([(z - face) / 1.5, y - TOP - 0.1 * np.maximum(-z, 0.0), np.abs(x) - LENGTH], axis=0) \
        + 0.8 * rough(places, 70) + 0.9 * noise(places, 7.0, 73) + 0.3 * ledges


def run_into(solid, ground):
    """The two as one, the corner between them filled in a curve that leaves each along it."""
    near = np.maximum(RUN - np.abs(solid - ground), 0.0) / RUN
    return np.minimum(solid, ground) - near * near * RUN / 4.0


def heights(row, column):
    image = bpy.data.images.load(os.path.join(HILLS, f'r{row}-c{column}.png'))
    image.colorspace_settings.name = 'Non-Color'
    texels = np.empty(len(image.pixels), np.float32)
    image.pixels.foreach_get(texels)
    grey = texels.reshape(SIDE + 1, SIDE + 1, 4)[::-1, :, 0].astype(np.float64)
    return LOWEST + (HIGHEST - LOWEST) * np.round(grey * 65535) / 65535


def ground_at(samples, x, z):
    """The ground's height at places in the cluster, by their metres from its corner."""
    column, row = np.floor(x).astype(int), np.floor(z).astype(int)
    u, v = x - column, z - row
    top = samples[row, column] * (1 - u) + samples[row, column + 1] * u
    low = samples[row + 1, column] * (1 - u) + samples[row + 1, column + 1] * u
    return top * (1 - v) + low * v


def write_grey(path, texels):
    side = texels.shape[0]
    rows = b''.join(b'\0' + row.tobytes() for row in texels.astype(np.uint8))
    chunk = lambda kind, data: struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as file:
        file.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', side, side, 8, 0, 0, 0, 0))
                   + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def export(name, materials, places, normals, faces, solid):
    """Laid of the materials, each by its name with which of the faces have it; solid as it is drawn, or else as its
    hull."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    used, faces = np.unique(faces, return_inverse=True)
    faces = faces.reshape(-1, 4)
    places, normals = places[used], normals[used]
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata([(x, -z, y) for x, y, z in places.tolist()], [], faces.tolist())
    mesh.polygons.foreach_set('use_smooth', [True] * len(mesh.polygons))
    mesh.normals_split_custom_set_from_vertices([(x, -z, y) for x, y, z in normals.tolist()])
    of = np.zeros(len(faces), np.int32)
    for index, (material, has) in enumerate(materials):
        mesh.materials.append(bpy.data.materials.new(material))
        of[has] = index
    mesh.polygons.foreach_set('material_index', of)
    for each in [name, f'collision-mesh-{name}'] if solid else [name]:
        bpy.context.scene.collection.objects.link(bpy.data.objects.new(each, mesh))
    os.makedirs(OUT, exist_ok=True)
    bpy.ops.export_scene.gltf(
        filepath=os.path.join(OUT, f'{name}.glb'), export_format='GLB', export_yup=True, export_apply=False,
        export_texcoords=False, export_animations=False)
    print(name, len(places), 'corners', 2 * len(faces), 'triangles')


# The cave, but for the rock no one sees: the outside of its shell, from under the ground.
samples = heights(0, -1)
corner = np.array([CAVE[0] + SIDE, CAVE[1]])
places, normals, faces = skin((-3.0, -1.5, -25.5), (37.5, 10.5, 12.0), cave, STEP)
buried = places[:, 1] < ground_at(samples, places[:, 0] + corner[0], places[:, 2] + corner[1]) - 0.8
hidden = buried & (room(places) > 0.3)
faces = faces[~hidden[faces].all(axis=1)]
middles = places[faces].mean(axis=1)
inside = (room(middles) < 0.3) & (middles[:, 0] > 1.5)
export('cave', [('ground', ~inside), ('ground-dirt', inside)], places, normals, faces, True)

# The hole: every square where the ground is in the cave's room, and some way into its rock.
fine = (np.arange(SIDE * 4) + 0.5) / 4.0
x, z = np.meshgrid(fine, fine)
near = np.stack([x - corner[0], ground_at(samples, x, z), z - corner[1]], -1)
open_ = (tunnel(near, 0.8) < 0.0) & (near[..., 1] > floor(near) - 0.1) & (near[..., 0] > 0.0)
marks = open_.reshape(SIDE, 4, SIDE, 4).any(axis=(1, 3))
write_grey(os.path.join(HILLS, 'holes', 'r0-c-1.png'), marks * 255)
rows, columns = np.nonzero(marks)
print('hole of', len(rows), 'squares, x', columns.min() - SIDE, 'to', columns.max() + 1 - SIDE, 'and z', rows.min(), 'to',
      rows.max() + 1)

# The cliff as one with the ground it stands in, less all of that ground it leaves as it was.
hills = heights(-1, -1)
over = lambda places: 0.9 * (places[..., 1] - ground_at(
    hills, places[..., 0] + CLIFF[0] + SIDE, places[..., 2] + CLIFF[1] + SIDE))
places, normals, faces = skin((-22.0, -1.0, -28.0), (22.0, 16.0, 12.0), lambda at: run_into(cliff(at), over(at)), STEP)
own = cliff(places) - over(places) < RUN
places[:, 1] -= SUNK
export('cliff', [('ground', slice(None))], places, normals, faces[own[faces].any(axis=1)], True)

for name, sides, seed in (('boulder-1', (1.7, 1.2, 1.35), 50), ('boulder-2', (0.9, 0.75, 1.1), 60)):
    box = np.array(sides) + 0.4
    export(name, [('ground-rock', slice(None))],
           *skin(-box, box, lambda at: stone(at, 0.0, sides, seed) + 0.12 * rough(at * 1.6, seed), FINE), False)
