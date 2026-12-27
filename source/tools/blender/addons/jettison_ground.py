# A Blender add-on to make ground in (docs/painting-ground.md, which says how it is installed and used, and
# docs/terrain.md, "Ground made in Blender"): it opens a cluster of a terrain as a grid to sculpt, with an image to paint for each material,
# draws the blend as the engine's ground program does (assets/shaders/include/ground.glsl), and writes back
# only the files that changed.
#
# The engine's axes are Y up and Z south, Blender's Z up and Y north, so (x, y, z) there is (x, -z, y) here. A
# cluster stands where it does in the game, and an image's first row is its northern edge.
#
# Roads (J136m) have a place here and are not built: their curves would be opened in open_cluster, beside the
# neighbours, and join the files changed_files returns, as text. The heights it reads stay the ground's own.
import colorsys
import filecmp
import functools
import hashlib
import json
import math
import os
import re
import shutil
import struct
import subprocess
import threading
from concurrent.futures import ThreadPoolExecutor

import bpy
import numpy as np
import OpenImageIO as oiio
from bpy.app.handlers import persistent
from bpy_extras.io_utils import ImportHelper

bl_info = {
    'name': 'Jettison ground',
    'description': "Sculpts and paints a terrain's clusters, blended nearly as the game draws them",
    'category': 'Paint',
    'location': '3D View > Sidebar > Ground',
    'blender': (5, 3, 0),
}

COLLECTION = 'Jettison ground'
TERRAIN = '.terrain.yaml'
MATERIAL = '.material.yaml'

# As the cook has them (source/tools/cook/Terrain.h): a height's greatest sample, and a square's texels of paint.
WHOLE_HEIGHT = 65535
PAINT_TEXELS = 2

# The blend's numbers, ground.glsl's: kGroundBand, kGroundLeastBand and kGroundLeastFacing.
BAND = 0.2
LEAST_BAND = 1.0e-4
LEAST_FACING = 0.57735027

# How many materials show at a point, the engine's everyday three.
SHOWN = 3

# What a material past the strongest keeps of its weight, so that as many alike as there are do not leave a hole,
# and the share under which one is taken not to be there.
TRACE = 1.0e-4
LEAST_SHARE = 1.0e-3

# A texture is read at the level of at most this many texels a side: 2 mm each at 2 m a repeat, and a quarter
# of the memory of the 2048 there are.
MOST_TEXELS = 1024

# The steepest slope of a normal map that its image here keeps, some 63 degrees, in 8 bits.
MOST_SLOPE = 2.0

# About how many squares a neighbour is shown in along its side, however many it has.
NEIGHBOUR_SQUARES = 128

# How far a point may be from its place on the grid, as a share of a square, and count as on it.
STRAY = 1.0e-3


class GroundError(Exception):
    pass


def scalar(text):
    text = text.strip()
    if text.startswith('['):
        return [scalar(value) for value in text[1:-1].split(',')]
    try:
        return float(text)
    except ValueError:
        return text.strip('"\'')


def read_yaml(path):
    # The little of YAML that terrains and materials are written in, since Blender has no reader of it: keys and
    # their values, and lists of the same, on lines of their own or in braces. Anything else is refused.
    with open(path, encoding='utf-8') as file:
        lines = file.read().splitlines()
    found, items, item = {}, None, None
    for number, line in enumerate(lines, 1):
        line = re.sub(r'(^|\s)#.*$', '', line).rstrip()
        if not line or line == '---':
            continue
        match = re.fullmatch(r'( *)(- +)?(?:\{(.*)\}|(\w+):(?: +(\S.*))?)', line)
        indent, dash, braces, key, value = match.groups() if match else (None,) * 5
        if dash and items is not None:
            item = {}
            items.append(item)
        into = item if dash or indent else found
        if match is None or into is None:
            raise GroundError(f'{path}, line {number}: this add-on cannot read "{line.strip()}"')
        if braces is not None:
            into.update((k, scalar(v)) for k, v in re.findall(r'(\w+): *(\[[^\]]*\]|[^,]+)', braces))
        elif value is not None:
            into[key] = scalar(value)
        else:
            items = into[key] = []
    return found


class Terrain:
    # A terrain's file, and where the files beside it are.
    def __init__(self, path):
        if not path.endswith(TERRAIN):
            raise GroundError(f'{path}: a terrain is a file named <name>{TERRAIN}')
        self.path = os.path.realpath(path)
        self.folder = self.path[:-len(TERRAIN)]
        # The content's root, which the terrain folder is in.
        self.root = os.path.dirname(os.path.dirname(self.path))
        source = read_yaml(self.path)
        try:
            self.lowest, self.highest = source['lowest'], source['highest']
            # The cook's own defaults (TerrainSource), for what the file leaves out.
            self.spacing = source.get('spacing', 1.0)
            self.tile = int(source.get('squares', 256))
            self.squares = self.tile * int(source.get('tiles', 4))
            self.materials = source['materials']
            self.names = [material['material'] for material in self.materials]
            for material in self.materials:
                for rule in {'slope', 'height'} & set(material):
                    nought, whole = material[rule]
                    if nought == whole:
                        raise ValueError(f'two different numbers for a {rule}')
            if not (self.lowest < self.highest and self.spacing > 0 and self.squares > 0):
                raise ValueError('its lowest under its highest, a spacing and squares')
        except (KeyError, TypeError, ValueError) as error:
            raise GroundError(f'{path}: a terrain needs {error}') from error

    @property
    def shape(self):
        # What the heights and the paint mean, which may not change under an open cluster.
        return [self.lowest, self.highest, self.spacing, self.tile, self.squares]

    def clusters(self):
        names = os.listdir(self.folder) if os.path.isdir(self.folder) else []
        matches = (re.fullmatch(r'r(-?\d+)-c(-?\d+)\.png', name) for name in names)
        return sorted((int(match[1]), int(match[2])) for match in matches if match)

    def heights_file(self, place):
        return os.path.join(self.folder, f'{name_of(place)}.png')

    def paint_file(self, material, place):
        return os.path.join(self.folder, material, f'{name_of(place)}.png')

    def metres(self, samples):
        # In single precision, as a mesh's points are.
        step = (self.highest - self.lowest) / WHOLE_HEIGHT
        return (self.lowest + samples.astype(np.float64) * step).astype(np.float32)

    def read_heights(self, place):
        return read_png(self.heights_file(place), self.squares + 1, 'uint16')

    def read_paint(self, material, place):
        path = self.paint_file(material, place)
        side = self.squares * PAINT_TEXELS
        return read_png(path, side, 'uint8') if os.path.exists(path) else np.zeros((side, side), np.uint8)


def name_of(place):
    return f'r{place[0]}-c{place[1]}'


def read_image(path):
    # Its pixels, the first row first, and its spec; alpha is a height or an occlusion here, so nothing is
    # multiplied by it.
    config = oiio.ImageSpec()
    config.attribute('oiio:UnassociatedAlpha', 1)
    source = oiio.ImageInput.open(path, config)
    if source is None:
        raise GroundError(f'{path}: {oiio.geterror()}')
    spec = source.spec()
    pixels = source.read_image(str(spec.format))
    problem = source.geterror()
    source.close()
    if pixels is None or problem:
        raise GroundError(f'{path}: {problem}')
    return pixels.reshape(spec.height, spec.width, spec.nchannels), spec


def read_png(path, side, kind):
    pixels, spec = read_image(path)
    if pixels.shape != (side, side, 1) or str(spec.format) != kind:
        raise GroundError(
            f'{path}: it should be grey, {kind} and {side} by {side}, and is {spec.nchannels} channels, '
            f'{spec.format} and {spec.width} by {spec.height}')
    return pixels[..., 0]


def write_png(path, pixels):
    pixels = np.ascontiguousarray(pixels if pixels.ndim == 3 else pixels[..., None])
    height, width, channels = pixels.shape
    spec = oiio.ImageSpec(width, height, channels, str(pixels.dtype))
    spec.attribute('oiio:UnassociatedAlpha', 1)
    out = oiio.ImageOutput.create('png')
    if not (out.open(path, spec) and out.write_image(pixels) and out.close()):
        raise GroundError(f'{path}: {out.geterror()}')


def beside(path):
    # Where a file is written before it takes its place: hidden, which the cook's watch passes over.
    return os.path.join(os.path.dirname(path), f'.{os.path.basename(path)}.saving')


def write_all(files):
    # Files by their paths: a grey image, text, or None for one to be taken away. Each is whole on the disk before
    # any takes its place, so a full disk or a crash leaves what there was.
    try:
        for path, content in files.items():
            if content is None:
                continue
            os.makedirs(os.path.dirname(path), exist_ok=True)
            if isinstance(content, str):
                with open(beside(path), 'w', encoding='utf-8', newline='') as file:
                    file.write(content)
            else:
                write_png(beside(path), content)
            with open(beside(path), 'rb+') as file:
                os.fsync(file.fileno())
        for path, content in files.items():
            if content is None:
                os.remove(path)
            else:
                os.replace(beside(path), path)
    finally:
        for path in files:
            if os.path.exists(beside(path)):
                os.remove(beside(path))


def digest(path):
    # A file's bytes, told apart from others; empty for one that is not there.
    if not os.path.exists(path):
        return ''
    with open(path, 'rb') as file:
        return hashlib.sha256(file.read()).hexdigest()


def with_materials(text, names):
    # A terrain's text with materials added to the end of its list, and nothing else touched.
    lines = text.splitlines(keepends=True)
    start = next(index for index, line in enumerate(lines) if line.startswith('materials:'))
    end, indent = start, '  '
    for index, line in enumerate(lines[start + 1:], start + 1):
        if re.match(r'[^\s#-]', line):
            break
        if line.strip() and not line.lstrip().startswith('#'):
            end = index
            item = re.match(r'( *)- ', line)
            indent = item[1] if item else indent
    if not lines[end].endswith('\n'):
        lines[end] += '\n'
    lines[end + 1:end + 1] = [f'{indent}- material: {name}\n' for name in names]
    return ''.join(lines)


def copy_live(terrain, live, files):
    # The terrain's files, as they now are, into the tree a running cook watches, where that is not the source.
    target = os.path.join(live, 'terrain')
    if not os.path.exists(os.path.join(target, os.path.basename(terrain.path))):
        raise GroundError(f'the live folder {live} has no terrain/{os.path.basename(terrain.path)}')
    source = os.path.dirname(terrain.path)
    if os.path.samefile(source, target):
        return
    paths = [terrain.path]
    for folder, _, names in os.walk(terrain.folder):
        paths += [os.path.join(folder, name) for name in names if name.endswith('.png')]
    for path in paths:
        copy = os.path.join(target, os.path.relpath(path, source))
        if os.path.exists(copy) and filecmp.cmp(path, copy, shallow=False):
            continue
        os.makedirs(os.path.dirname(copy), exist_ok=True)
        shutil.copyfile(path, beside(copy))
        os.replace(beside(copy), copy)
    for path, content in files.items():
        copy = os.path.join(target, os.path.relpath(path, source))
        if content is None and os.path.exists(copy):
            os.remove(copy)


def material_files(roots):
    # Each material's file and the content root it is in, by name; of two alike the first root's.
    found = {}
    for root in roots:
        for folder, _, names in os.walk(os.path.join(root, 'materials')):
            for name in sorted(names):
                if name.endswith(MATERIAL):
                    found.setdefault(name[:-len(MATERIAL)], (os.path.join(folder, name), root))
    return found


class Layer:
    # How a material is laid, as the cook reads it (ReadGroundLayer), and its images for Blender.
    def __init__(self, path, root):
        source = read_yaml(path)
        values = {each['name']: each['value'] for each in source.get('parameters', []) if 'value' in each}
        self.repeat, self.relief = values.get('ground', [0.0, 0.0])[:2]
        self.roughness = values.get('metallicRoughness', [0.0, 1.0])[1]
        self.normal_scale = values.get('normalScale', [1.0])[0]
        self.tint = values.get('baseColor', [1.0, 1.0, 1.0])[:3]
        self.maps = {each['slot']: os.path.join(root, each['path'])
                     for each in source.get('textures', []) if 'path' in each}
        self.can_be_laid = source.get('program') == 'mesh' and self.repeat > 0.0

    def files(self, ktx):
        # Its colour, whose alpha is its height, and its slopes and roughness in one image, so that eight
        # materials fit in what a shader may read.
        return prepared(self.maps['baseColor'], ktx), self.surface(ktx)

    def surface(self, ktx):
        sources = [self.maps[slot] for slot in ('normal', 'orm') if slot in self.maps]
        path = cached('surface', *sources, self.normal_scale, self.roughness)
        if is_fresh(path, sources):
            return path
        flat = np.array([[[128, 128, 255]]], np.uint8)
        normal = read_image(prepared(self.maps['normal'], ktx))[0] if 'normal' in self.maps else flat
        orm = read_image(prepared(self.maps['orm'], ktx))[0] if 'orm' in self.maps else flat | 255
        side = max(len(normal), len(orm))
        # The smaller repeats its texels.
        normal, orm = (a[np.arange(side) * len(a) // side][:, np.arange(side) * len(a[0]) // side]
                       for a in (normal, orm))
        # NormalSlope's least z (assets/shaders/include/normal_map.glsl).
        vector = normal.astype(np.float32) / 127.5 - 1.0
        slope = vector[..., :2] * self.normal_scale / np.maximum(vector[..., 2:3], 0.1)
        surface = np.empty((side, side, 3), np.uint8)
        surface[..., :2] = np.round((np.clip(slope / MOST_SLOPE, -1.0, 1.0) * 0.5 + 0.5) * 255.0)
        surface[..., 2] = np.round(orm[..., 1] * min(self.roughness, 1.0))
        part = part_of(path)
        write_png(part, surface)
        os.replace(part, path)
        return path


def cached(*key):
    # Where an image made for Blender is kept, so that opening again needs neither the time nor the tool.
    folder = os.path.join(os.environ.get('XDG_CACHE_HOME') or os.path.expanduser('~/.cache'), 'jettison-ground')
    os.makedirs(folder, exist_ok=True)
    return os.path.join(folder, hashlib.sha256(repr(key).encode()).hexdigest()[:32] + '.png')


def part_of(path):
    # Where a thread writes one, since two materials may share it. Its name ends as an image's, which the tool goes by.
    return f'{path}.{os.getpid()}-{threading.get_ident()}.png'


def is_fresh(path, sources):
    return os.path.exists(path) and all(os.path.getmtime(path) > os.path.getmtime(source) for source in sources)


def prepared(path, ktx):
    # A texture as an image Blender reads: itself, or a level of a KTX2 file, which Blender cannot read, taken out
    # by the project's own tool.
    if not path.endswith('.ktx2'):
        return path
    image = cached(path)
    if is_fresh(image, [path]):
        return image
    if not ktx:
        raise GroundError('no ktx tool found: start Blender from the project\'s shell, or name it under Folders')
    with open(path, 'rb') as file:
        header = file.read(48)
    # The KTX2 header's pixelWidth and levelCount (Khronos, KTX 2.0, 3).
    width, levels = struct.unpack_from('<I', header, 20)[0], struct.unpack_from('<I', header, 40)[0]
    level = 0
    while width >> level > MOST_TEXELS and level + 1 < levels:
        level += 1
    part = part_of(image)
    run = subprocess.run(
        [ktx, 'extract', '--transcode', 'rgba8', '--level', str(level), path, part], capture_output=True, text=True)
    if run.returncode != 0:
        raise GroundError(f'{path}: {run.stderr.strip() or run.stdout.strip()}')
    os.replace(part, image)
    return image


class Nodes:
    # A tree's nodes, made by what they work out.
    def __init__(self, tree):
        self.tree = tree
        tree.nodes.clear()

    def add(self, kind, inputs=(), **settings):
        node = self.tree.nodes.new(kind)
        for name, value in settings.items():
            setattr(node, name, value)
        for index, value in inputs:
            if isinstance(value, bpy.types.NodeSocket):
                self.tree.links.new(value, node.inputs[index])
            else:
                node.inputs[index].default_value = value
        return node

    def math(self, operation, *values, clamp=False):
        return self.add('ShaderNodeMath', enumerate(values), operation=operation, use_clamp=clamp).outputs[0]

    def vector(self, operation, *values):
        return self.add('ShaderNodeVectorMath', enumerate(values), operation=operation).outputs[0]

    def scale(self, vector, by):
        return self.add('ShaderNodeVectorMath', ((0, vector), ('Scale', by)), operation='SCALE').outputs[0]

    def combine(self, x, y, z):
        return self.add('ShaderNodeCombineXYZ', enumerate((x, y, z))).outputs[0]

    def split(self, vector):
        return self.add('ShaderNodeSeparateXYZ', ((0, vector),)).outputs

    def mix(self, first, second, share):
        # Between two numbers.
        return self.math('MULTIPLY_ADD', self.math('SUBTRACT', second, first), share, first)

    def mix_vectors(self, first, second, share):
        # The Mix node's sockets of every type are there at once: 4, 5 and the output 1 are its vectors'.
        node = self.add('ShaderNodeMix', ((0, share), (4, first), (5, second)), data_type='VECTOR')
        return node.outputs[1]

    def image(self, image, vector, extension='REPEAT'):
        return self.add('ShaderNodeTexImage', ((0, vector),), image=image, extension=extension).outputs


def weights_of(nodes, terrain, masks, height, lean):
    # Each material's share of a place, as the cook has it (TerrainPaint::Tile): the rules in the list's order over
    # the first material, then all the paint in the same order. Worked out from the last laid to the first, so that
    # each takes its part of what those over it leave.
    left = 1.0
    weights = [0.0] * len(terrain.materials)

    def lay(index, over):
        nonlocal left
        weights[index] = nodes.math('MULTIPLY_ADD', over, left, weights[index])
        left = nodes.math('MULTIPLY', left, nodes.math('SUBTRACT', 1.0, over))

    for index in reversed(range(len(terrain.materials))):
        lay(index, masks[index])
    for index in reversed(range(1, len(terrain.materials))):
        over = None
        for rule, value in (('slope', lean), ('height', height)):
            if rule in terrain.materials[index]:
                nought, whole = terrain.materials[index][rule]
                part = nodes.math(
                    'MULTIPLY_ADD', value, 1.0 / (whole - nought), -nought / (whole - nought), clamp=True)
                over = part if over is None else nodes.math('MULTIPLY', over, part)
        if over is not None:
            lay(index, over)
    weights[0] = nodes.math('ADD', weights[0], left)
    return weights


def strongest(nodes, weights):
    # StrongestMaterials: the next one's weight taken from each, and what is left scaled to one.
    ordered = [0.0] * (SHOWN + 1)
    for weight in weights:
        for index, held in enumerate(ordered):
            ordered[index] = nodes.math('MAXIMUM', held, weight)
            if index < SHOWN:
                weight = nodes.math('MINIMUM', held, weight)
    shares = [nodes.math(
        'MAXIMUM', nodes.math('SUBTRACT', weight, ordered[SHOWN]), nodes.math('MULTIPLY', weight, TRACE))
        for weight in weights]
    whole = 0.0
    for share in shares:
        whole = nodes.math('ADD', whole, share)
    return [nodes.math('DIVIDE', share, whole) for share in shares]


def blend_group(terrain, layers):
    # BlendGround (assets/shaders/include/ground.glsl), a node for a line of it: a group from the masks to a surface,
    # one for the clusters there are. A layer is its Layer and two images, or None where it could not be read, which
    # is drawn as a flat colour of its own.
    group = bpy.data.node_groups.new(COLLECTION, 'ShaderNodeTree')
    for name in terrain.names:
        group.interface.new_socket(name, in_out='INPUT', socket_type='NodeSocketFloat')
    group.interface.new_socket('Surface', in_out='OUTPUT', socket_type='NodeSocketShader')
    nodes = Nodes(group)
    masks = nodes.add('NodeGroupInput').outputs
    geometry = nodes.add('ShaderNodeNewGeometry').outputs
    normal = geometry['Normal']
    east, north, height = nodes.split(geometry['Position'])
    facing = nodes.split(nodes.vector('ABSOLUTE', normal))
    lean = nodes.math('DEGREES', nodes.math('ARCCOSINE', nodes.split(normal)[2]))
    shares = strongest(nodes, weights_of(nodes, terrain, masks, height, lean))

    # Laid from above, and where it is steep from the side it faces more squarely.
    faces_east = nodes.math('GREATER_THAN', facing[0], facing[1])
    square_up = nodes.math('MAXIMUM', nodes.math('SUBTRACT', facing[2], LEAST_FACING), 0.0)
    square_side = nodes.math(
        'MAXIMUM', nodes.math('SUBTRACT', nodes.math('MAXIMUM', facing[0], facing[1]), LEAST_FACING), 0.0)
    steep = nodes.math(
        'DIVIDE', square_side, nodes.math('MAXIMUM', nodes.math('ADD', square_up, square_side), 1.0e-6))
    from_above = nodes.combine(east, north, 0.0)
    from_side = nodes.combine(
        nodes.mix(east, nodes.math('MULTIPLY', north, -1.0), faces_east), height, 0.0)

    relief = 0.0
    drawn = []
    for index, (share, layer) in enumerate(zip(shares, layers)):
        if layer is None:
            tone = colorsys.hsv_to_rgb(index * 0.618 % 1.0, 0.5, 0.3)
            flat = nodes.combine(0.5, 0.5, 1.0)
            drawn.append((nodes.combine(*tone), 0.0, flat, flat))
            continue
        lay, colour_image, surface_image = layer
        above = nodes.scale(from_above, 1.0 / lay.repeat)
        side = nodes.scale(from_side, 1.0 / lay.repeat)
        colour_above, colour_side = nodes.image(colour_image, above), nodes.image(colour_image, side)
        colour = nodes.vector(
            'MULTIPLY', nodes.mix_vectors(colour_above[0], colour_side[0], steep), lay.tint)
        depth = nodes.math(
            'MULTIPLY', nodes.math('SUBTRACT', nodes.mix(colour_above[1], colour_side[1], steep), 1.0), lay.relief)
        relief = nodes.math('MULTIPLY_ADD', share, lay.relief, relief)
        drawn.append((colour, depth, nodes.image(surface_image, above)[0], nodes.image(surface_image, side)[0]))

    # Each lifted by its share of the relief, and what is near the highest shows.
    lifted = []
    top = -1.0e6
    for share, (_, depth, _, _) in zip(shares, drawn):
        absent = nodes.math('LESS_THAN', share, LEAST_SHARE)
        lift = nodes.math('MULTIPLY_ADD', relief, share, nodes.math('MULTIPLY_ADD', absent, -1.0e3, depth))
        lifted.append(lift)
        top = nodes.math('MAXIMUM', top, lift)
    band = nodes.math('MAXIMUM', nodes.math('MULTIPLY', relief, BAND), LEAST_BAND)
    under = nodes.math('SUBTRACT', band, top)
    shows = [nodes.math('MULTIPLY', share, nodes.math('MAXIMUM', nodes.math('ADD', lift, under), 0.0))
             for share, lift in zip(shares, lifted)]
    shown = 0.0
    for each in shows:
        shown = nodes.math('ADD', shown, each)
    sums = [(0.0, 0.0, 0.0)] * 3
    for each, (colour, _, above, side) in zip(shows, drawn):
        part = nodes.math('DIVIDE', each, shown)
        sums = [nodes.vector('MULTIPLY_ADD', value, part, so_far)
                for value, so_far in zip((colour, above, side), sums)]

    # The slopes as a tilt, along the axis each was laid (TiltAlongAxis).
    def slopes(surface, share):
        return nodes.split(nodes.scale(
            nodes.vector('MULTIPLY_ADD', surface, (2.0, 2.0, 0.0), (-1.0, -1.0, 0.0)),
            nodes.math('MULTIPLY', share, MOST_SLOPE)))

    above = slopes(sums[1], nodes.math('SUBTRACT', 1.0, steep))
    side = slopes(sums[2], steep)
    along_east = nodes.math('MULTIPLY', side[0], nodes.math('SUBTRACT', 1.0, faces_east))
    along_north = nodes.math('MULTIPLY', side[0], faces_east)
    tilt = nodes.combine(
        nodes.math('ADD', above[0], along_east), nodes.math('SUBTRACT', above[1], along_north), side[1])
    roughness = nodes.mix(nodes.split(sums[1])[2], nodes.split(sums[2])[2], steep)
    surface = nodes.add('ShaderNodeBsdfPrincipled', (
        # The game's ground mirrors no sky, which here would pale it.
        ('Base Color', sums[0]), ('Roughness', roughness), ('Specular IOR Level', 0.0),
        ('Normal', nodes.vector('NORMALIZE', nodes.vector('ADD', normal, tilt)))))
    nodes.add('NodeGroupOutput', ((0, surface.outputs[0]),))
    return group


def lay_masks(material, group, masks):
    nodes = Nodes(material.node_tree)
    at = nodes.add('ShaderNodeUVMap', uv_map='UVMap').outputs[0]
    # A mask's red, which is what is saved.
    paint = [nodes.split(nodes.image(mask, at, 'EXTEND')[0])[0] for mask in masks]
    surface = nodes.add('ShaderNodeGroup', node_tree=group)
    for index, value in enumerate(paint):
        material.node_tree.links.new(value, surface.inputs[index])
    nodes.add('ShaderNodeOutputMaterial', ((0, surface.outputs[0]),))


class GroundMaterial(bpy.types.PropertyGroup):
    mask: bpy.props.PointerProperty(type=bpy.types.Image)
    # Added here, and not in the terrain's file until it is saved.
    is_new: bpy.props.BoolProperty()


class Ground(bpy.types.PropertyGroup):
    # On the cluster's object, so that undo and a .blend file keep it with its paint. A material's name is its item's.
    path: bpy.props.StringProperty()
    row: bpy.props.IntProperty()
    column: bpy.props.IntProperty()
    materials: bpy.props.CollectionProperty(type=GroundMaterial)
    # The terrain's shape, the materials as they were laid, and the digests of the files as they were read, in JSON.
    shape: bpy.props.StringProperty()
    laid: bpy.props.StringProperty()
    digests: bpy.props.StringProperty()
    unread: bpy.props.StringProperty()


def ground_object():
    collection = bpy.data.collections.get(COLLECTION)
    return next((obj for obj in collection.objects if obj.jettison_ground.path), None) if collection else None


def own_library():
    # The engine's own ground materials, where this file is, or is a link to, the engine's.
    here = os.path.dirname(os.path.realpath(__file__))
    content = os.path.normpath(os.path.join(here, '..', '..', '..', 'test', 'content'))
    return content if os.path.isdir(content) else ''


def preferences():
    return bpy.context.preferences.addons[__name__].preferences


def roots_of(terrain):
    library = preferences().library
    return [terrain.root] + ([bpy.path.abspath(library)] if library else [])


def new_mask(name, paint):
    side = len(paint)
    image = bpy.data.images.new(name, side, side, alpha=False)
    image.colorspace_settings.name = 'Non-Color'
    pixels = np.ones((side, side, 4), np.float32)
    pixels[..., :3] = paint[::-1, :, None] / np.float32(255)
    image.pixels.foreach_set(pixels.ravel())
    # Into the .blend file, which would otherwise save it black.
    image.pack()
    return image


def paint_of(image):
    pixels = np.empty(len(image.pixels), np.float32)
    image.pixels.foreach_get(pixels)
    red = pixels.reshape(image.size[1], image.size[0], 4)[::-1, :, 0]
    return np.round(red * 255).astype(np.uint8)


def new_grid(name, terrain, place, samples, lines):
    # A cluster's samples as a mesh, those of the lines given, each way.
    across = len(lines)
    along = lines.astype(np.float32) * np.float32(terrain.spacing)
    points = np.empty((across, across, 3), np.float32)
    points[..., 0] = along
    points[..., 1] = -along[:, None]
    points[..., 2] = terrain.metres(samples[np.ix_(lines, lines)])
    index = np.arange(across * across, dtype=np.int32).reshape(across, across)
    # North-west, south-west, south-east, north-east: anticlockwise from above.
    corners = np.stack((index[:-1, :-1], index[1:, :-1], index[1:, 1:], index[:-1, 1:]), -1).ravel()
    mesh = bpy.data.meshes.new(name)
    mesh.vertices.add(points.size // 3)
    mesh.vertices.foreach_set('co', points.ravel())
    mesh.loops.add(len(corners))
    mesh.loops.foreach_set('vertex_index', corners)
    mesh.polygons.add(len(corners) // 4)
    mesh.polygons.foreach_set('loop_start', np.arange(0, len(corners), 4, dtype=np.int32))
    size = np.float32(terrain.squares * terrain.spacing)
    uvs = points.reshape(-1, 3)[corners, :2] / size + np.array([0.0, 1.0], np.float32)
    mesh.uv_layers.new(name='UVMap').uv.foreach_set('vector', uvs.ravel())
    mesh.update(calc_edges=True)
    mesh.shade_smooth()
    # Blender's sculpting mirrors a stroke unless it is told not to.
    mesh.use_mirror_x = mesh.use_mirror_y = mesh.use_mirror_z = False
    obj = bpy.data.objects.new(name, mesh)
    obj.location = (place[1] * float(size), -place[0] * float(size), 0.0)
    obj.lock_location = obj.lock_rotation = obj.lock_scale = (True, True, True)
    return obj


def show_materials(obj, terrain):
    # The materials that draw a cluster and its neighbours, made again: which materials there are, or how they lie,
    # has changed. Returns what could not be read.
    for each in bpy.data.collections[COLLECTION].objects:
        ground = each.jettison_ground
        for name in terrain.names:
            if name not in ground.materials:
                add_mask(ground, terrain, name)
    files = material_files(roots_of(terrain))
    ktx = bpy.path.abspath(preferences().ktx) or shutil.which('ktx')
    problems = []

    def read(name):
        try:
            if name not in files:
                raise GroundError(f'no {name}{MATERIAL} in the content or the library')
            layer = Layer(*files[name])
            if not layer.can_be_laid or 'baseColor' not in layer.maps:
                raise GroundError('ground cannot be laid of it: it needs the program mesh, a colour and "ground"')
            return (layer, *layer.files(ktx))
        except (GroundError, OSError) as error:
            problems.append(f'{name}: {error}')
        return None

    with ThreadPoolExecutor() as pool:
        found = list(pool.map(read, terrain.names))
    layers = []
    for layer in found:
        if layer is not None:
            images = [bpy.data.images.load(path, check_existing=True) for path in layer[1:]]
            for image, space in zip(images, ('sRGB', 'Non-Color')):
                image.reload()
                image.colorspace_settings.name = space
                # Its alpha is a height, and its colour stands without it.
                image.alpha_mode = 'CHANNEL_PACKED'
            layer = (layer[0], *images)
        layers.append(layer)
    last = bpy.data.node_groups.get(COLLECTION)
    group = blend_group(terrain, layers)
    for each in bpy.data.collections[COLLECTION].objects:
        masks = {item.name: item.mask for item in each.jettison_ground.materials}
        lay_masks(each.data.materials[0], group, [masks[name] for name in terrain.names])
    if last:
        bpy.data.node_groups.remove(last)
        group.name = COLLECTION
    ground = obj.jettison_ground
    ground.laid = json.dumps(terrain.materials)
    ground.unread = '\n'.join(problems)
    return problems


def add_mask(ground, terrain, material):
    place = (ground.row, ground.column)
    step = 1 if ground.path else neighbour_step(terrain)
    item = ground.materials.add()
    item.name = material
    item.mask = new_mask(
        f'{material} {name_of(place)}', terrain.read_paint(material, place)[step // 2::step, step // 2::step])
    if ground.path:
        remember(ground, terrain.paint_file(material, place))
    return item


# The files as this add-on last read or wrote them, which undoing past a save does not take back as it does what is
# kept on the object.
last_known = {}


def remember(ground, path):
    # A file as it is, to see at a save whether anything else has written it.
    last_known[path] = digest(path)
    ground.digests = json.dumps({**json.loads(ground.digests or '{}'), path: last_known[path]})


def neighbour_step(terrain):
    return max(1, terrain.squares // NEIGHBOUR_SQUARES)


def neighbour_lines(terrain):
    # Those of a neighbour's samples that are shown, its last among them.
    return np.unique(np.append(np.arange(0, terrain.squares, neighbour_step(terrain)), terrain.squares))


def close_cluster():
    # What was open here goes; no file is touched.
    collection = bpy.data.collections.get(COLLECTION)
    if collection is None:
        return
    if bpy.context.mode != 'OBJECT':
        bpy.ops.object.mode_set(mode='OBJECT')
    gone = [collection]
    for obj in collection.objects:
        gone += [obj, obj.data, *obj.data.materials]
        gone += [item.mask for item in obj.jettison_ground.materials if item.mask]
    bpy.data.batch_remove(gone)


def open_cluster(terrain, place):
    clusters = terrain.clusters()
    if not clusters:
        raise GroundError(f'{terrain.folder}: no heights there, named r<row>-c<column>.png')
    if place not in clusters:
        raise GroundError(f'{terrain.path}: it has no cluster {name_of(place)}, but {", ".join(map(name_of, clusters))}')
    # All that can fail to be read is read before what is open is closed.
    around = [place] + [(place[0] + down, place[1] + right) for down in (-1, 0, 1) for right in (-1, 0, 1)
                        if (down or right) and (place[0] + down, place[1] + right) in clusters]
    heights = {each: terrain.read_heights(each) for each in around}
    for each in around:
        for name in terrain.names:
            terrain.read_paint(name, each)
    close_cluster()
    collection = bpy.data.collections.new(COLLECTION)
    bpy.context.scene.collection.children.link(collection)
    for each in around:
        is_open = each == place
        lines = np.arange(terrain.squares + 1) if is_open else neighbour_lines(terrain)
        obj = new_grid(f'ground {name_of(each)}', terrain, each, heights[each], lines)
        collection.objects.link(obj)
        obj.data.materials.append(bpy.data.materials.new(obj.name))
        ground = obj.jettison_ground
        ground.row, ground.column = each
        if is_open:
            ground.path = terrain.path
            ground.shape = json.dumps(terrain.shape)
            remember(ground, terrain.heights_file(place))
            opened = obj
        else:
            obj.hide_select = True
    for obj in bpy.context.selected_objects:
        obj.select_set(False)
    opened.select_set(True)
    bpy.context.view_layer.objects.active = opened
    # The engine's tonemap, so that a colour is not far from the game's.
    bpy.context.scene.view_settings.view_transform = 'Khronos PBR Neutral'
    show_cluster(opened, terrain)
    return show_materials(opened, terrain)


def show_cluster(obj, terrain):
    size = terrain.squares * terrain.spacing
    for window in bpy.context.window_manager.windows:
        for area in window.screen.areas:
            if area.type != 'VIEW_3D':
                continue
            space = area.spaces.active
            space.shading.type = 'MATERIAL'
            # Its neighbours too, corner to corner.
            space.clip_end = max(space.clip_end, 5.0 * size)
            space.region_3d.view_location = obj.location + obj.data.vertices[len(obj.data.vertices) // 2].co
            space.region_3d.view_distance = size


def samples_of(obj, terrain, before, notes):
    # The samples a mesh stands for: those of the file wherever a point is where they put it, exactly.
    mesh = obj.data
    side = terrain.squares + 1
    if obj.mode == 'EDIT':
        obj.update_from_editmode()
    if len(mesh.vertices) != side * side:
        raise GroundError(
            f'the ground has {len(mesh.vertices)} points and not {side * side}: points were added or taken away '
            '(by a remesh, dynamic topology or in Edit Mode), and heights are one a square. Undo that')
    if obj.modifiers or mesh.shape_keys:
        raise GroundError('the ground has modifiers or shape keys, which are not saved: apply or remove them')
    points = np.empty(side * side * 3, np.float32)
    mesh.vertices.foreach_get('co', points)
    points = points.reshape(side, side, 3)
    along = np.arange(side) * terrain.spacing
    strayed = np.maximum(np.abs(points[..., 0] - along), np.abs(points[..., 1] + along[:, None]))
    if count := np.count_nonzero(strayed > STRAY * terrain.spacing):
        notes.append(f'{count} points were moved sideways, and only heights are kept')
    metres = points[..., 2]
    if not np.isfinite(metres).all():
        raise GroundError('the ground has points at no height at all. Undo what made them')
    steps = np.round((metres.astype(np.float64) - terrain.lowest) / (terrain.highest - terrain.lowest) * WHOLE_HEIGHT)
    if count := np.count_nonzero((steps < 0) | (steps > WHOLE_HEIGHT)):
        notes.append(f'{count} points are outside the {terrain.lowest:g} to {terrain.highest:g} m that '
                     f'{os.path.basename(terrain.path)} allows, and were cut off there')
    samples = np.clip(steps, 0, WHOLE_HEIGHT).astype(np.uint16)
    return np.where(metres == terrain.metres(before), before, samples)


def terrain_of(ground):
    # The terrain an open cluster is of, as its file now is, with the materials added here, and the names of those.
    terrain = Terrain(ground.path)
    if json.dumps(terrain.shape) != ground.shape:
        raise GroundError(f"{terrain.path}: its heights' range, spacing or squares have changed since it was opened. "
                          'Open it again')
    added = [item.name for item in ground.materials if item.is_new and item.name not in terrain.names]
    terrain.materials += [{'material': name} for name in added]
    terrain.names += added
    return terrain, added


def changed_files(obj, notes):
    # What saving would write, by path, as write_all takes it: only what differs from what is there.
    ground = obj.jettison_ground
    place = (ground.row, ground.column)
    terrain, added = terrain_of(ground)
    files = {}
    if added:
        with open(terrain.path, encoding='utf-8', newline='') as file:
            files[terrain.path] = with_materials(file.read(), added)
    before = terrain.read_heights(place)
    samples = samples_of(obj, terrain, before, notes)
    if (samples != before).any():
        files[terrain.heights_file(place)] = samples
        # The samples on a join are in the files either side of it.
        ours = {-1: slice(0, 1), 0: slice(None), 1: slice(-1, None)}
        for other in terrain.clusters():
            down, right = other[0] - place[0], other[1] - place[1]
            if other == place or abs(down) > 1 or abs(right) > 1:
                continue
            theirs = terrain.read_heights(other)
            shared = theirs[ours[-down], ours[-right]]
            if (shared != samples[ours[down], ours[right]]).any():
                shared[...] = samples[ours[down], ours[right]]
                files[terrain.heights_file(other)] = theirs
    for item in ground.materials:
        if item.name not in terrain.names:
            continue
        was = terrain.read_paint(item.name, place)
        if item.mask is None or tuple(item.mask.size) != was.shape:
            raise GroundError(f'the paint of {item.name} is gone or of another size. Undo what changed it')
        paint = paint_of(item.mask)
        if (paint != was).any():
            files[terrain.paint_file(item.name, place)] = paint if paint.any() else None
    return files


def changed_on_disk(ground):
    return [path for path, was in json.loads(ground.digests).items()
            if digest(path) not in (was, last_known.get(path))]


def short(paths):
    return ', '.join(os.path.join(*path.split(os.sep)[-2:]) for path in paths)


def save_cluster(obj):
    # Writes what has changed; returns those files and what to tell the user.
    ground = obj.jettison_ground
    notes = []
    files = changed_files(obj, notes)
    write_all(files)
    terrain, _ = terrain_of(ground)
    for item in ground.materials:
        item.is_new = False
    for path in json.loads(ground.digests):
        remember(ground, path)
    for item in ground.materials:
        if item.mask.is_dirty:
            item.mask.pack()
    for each in bpy.data.collections[COLLECTION].objects:
        place = (each.jettison_ground.row, each.jettison_ground.column)
        if each == obj or terrain.heights_file(place) not in files:
            continue
        lines = neighbour_lines(terrain)
        points = np.empty(len(lines) ** 2 * 3, np.float32)
        each.data.vertices.foreach_get('co', points)
        points[2::3] = terrain.metres(terrain.read_heights(place)[np.ix_(lines, lines)]).ravel()
        each.data.vertices.foreach_set('co', points)
        each.data.update()
    if json.dumps(terrain.materials) != ground.laid:
        show_materials(obj, terrain)
    if live := preferences().live:
        try:
            copy_live(terrain, bpy.path.abspath(live), files)
        except (GroundError, OSError) as error:
            notes.append(f'saved, but not copied for the running game: {error}')
    return files, notes


class GroundOperator:
    # An operator that says what is wrong and leaves everything as it was.
    def execute(self, context):
        try:
            return self.run(context) or {'FINISHED'}
        except (GroundError, OSError) as error:
            self.report({'ERROR'}, str(error))
            return {'CANCELLED'}

    @classmethod
    def poll(cls, context):
        return ground_object() is not None

    def tell(self, notes):
        for note in notes:
            self.report({'WARNING'}, note)


class GROUND_OT_open(GroundOperator, bpy.types.Operator, ImportHelper):
    bl_idname = 'ground.open'
    bl_label = 'Open Ground'
    bl_description = 'Opens a cluster of a terrain, to sculpt and paint'
    bl_options = {'REGISTER', 'UNDO'}

    filename_ext = TERRAIN
    filter_glob: bpy.props.StringProperty(default=f'*{TERRAIN}', options={'HIDDEN'})
    row: bpy.props.IntProperty(name='Row', description='Which cluster, going south')
    column: bpy.props.IntProperty(name='Column', description='Which cluster, going east')
    # Blender would give the next call the last one's answer.
    discard: bpy.props.BoolProperty(
        name='Discard Changes', description='Close what is open, though it has changes that are not saved',
        options={'SKIP_SAVE'})
    is_move: bpy.props.BoolProperty(options={'HIDDEN', 'SKIP_SAVE'})

    @classmethod
    def poll(cls, context):
        return True

    def invoke(self, context, event):
        # From the map of clusters the file is known.
        if not self.is_move:
            return super().invoke(context, event)
        try:
            unsaved = changed_files(ground_object(), [])
        except (GroundError, OSError) as error:
            unsaved = [str(error)]
        if not unsaved:
            return self.execute(context)
        self.discard = True
        return context.window_manager.invoke_confirm(
            self, event, title='Close without saving?', message=f'Not saved: {short(unsaved)}',
            confirm_text='Discard Changes', icon='WARNING')

    def run(self, context):
        obj = ground_object()
        if obj and not self.discard and (unsaved := changed_files(obj, [])):
            raise GroundError(f'not saved: {short(unsaved)}. Save, or open with Discard Changes')
        terrain = Terrain(self.filepath)
        self.tell(open_cluster(terrain, (self.row, self.column)))


class GROUND_OT_sculpt(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.sculpt'
    bl_label = 'Sculpt'
    bl_description = 'Sculpts the heights, each point moving up and down only'

    def run(self, context):
        context.view_layer.objects.active = ground_object()
        bpy.ops.object.mode_set(mode='SCULPT')
        sculpt = context.tool_settings.sculpt
        sculpt.lock_x = sculpt.lock_y = True


class GROUND_OT_paint(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.paint'
    bl_label = 'Paint'
    bl_description = 'Paints with this material. Hold Ctrl to take it away'

    material: bpy.props.StringProperty()

    def run(self, context):
        obj = ground_object()
        item = obj.jettison_ground.materials.get(self.material)
        if item is None:
            raise GroundError(f'the ground has no material {self.material}')
        context.view_layer.objects.active = obj
        bpy.ops.object.mode_set(mode='TEXTURE_PAINT')
        paint = context.tool_settings.image_paint
        paint.mode = 'IMAGE'
        paint.canvas = item.mask
        # A mask is white where its material lies, whatever the brush was last used for.
        for colours in filter(None, (paint.brush, paint.unified_paint_settings)):
            colours.color = (1.0, 1.0, 1.0)
            colours.secondary_color = (0.0, 0.0, 0.0)


class GROUND_OT_add_material(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.add_material'
    bl_label = 'Add Material'
    bl_description = 'Adds a material of the library to those of the terrain, over the others'
    bl_options = {'REGISTER', 'UNDO'}
    bl_property = 'material'

    # Blender keeps no copy of a list's strings that a function gives it.
    choices = []

    def list_choices(self, context):
        choices = GROUND_OT_add_material.choices
        choices.clear()
        try:
            terrain, _ = terrain_of(ground_object().jettison_ground)
            for name, (path, root) in sorted(material_files(roots_of(terrain)).items()):
                if name not in terrain.names and can_be_laid(path, root, terrain):
                    choices.append((name, name, path))
        except (GroundError, OSError):
            pass
        return choices

    material: bpy.props.EnumProperty(name='Material', items=list_choices)

    def invoke(self, context, event):
        context.window_manager.invoke_search_popup(self)
        return {'RUNNING_MODAL'}

    def run(self, context):
        obj = ground_object()
        ground = obj.jettison_ground
        if not self.material:
            raise GroundError('no other material that ground can be laid of was found')
        terrain, _ = terrain_of(ground)
        add_mask(ground, terrain, self.material).is_new = True
        terrain, _ = terrain_of(ground)
        self.tell(show_materials(obj, terrain))


@functools.lru_cache(maxsize=None)
def layer_of(path, root, _):
    # Kept until the file changes: Blender asks for the list of them at every key typed in its search.
    return Layer(path, root)


def can_be_laid(path, root, terrain):
    try:
        layer = layer_of(path, root, os.path.getmtime(path))
    except (GroundError, OSError):
        return False
    repeats = terrain.tile * terrain.spacing / layer.repeat if layer.can_be_laid else 0.0
    # The cook refuses a repeat that would break off at a tile's edge.
    return repeats >= 1.0 and abs(repeats - round(repeats)) < 1.0e-4


class GROUND_OT_save(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.save'
    bl_label = 'Save Ground'
    bl_description = 'Writes the heights and paint that have changed to the terrain\'s files'

    overwrite: bpy.props.BoolProperty(
        name='Overwrite', description='Write over files that something else has changed since they were opened',
        options={'SKIP_SAVE'})

    def invoke(self, context, event):
        changed = changed_on_disk(ground_object().jettison_ground)
        if not changed:
            return self.execute(context)
        self.overwrite = True
        return context.window_manager.invoke_confirm(
            self, event, title='Write over changes?', message=f'Changed since they were opened: {short(changed)}',
            confirm_text='Overwrite', icon='WARNING')

    def run(self, context):
        obj = ground_object()
        changed = changed_on_disk(obj.jettison_ground)
        if changed and not self.overwrite:
            raise GroundError(f'changed since they were opened: {short(changed)}')
        files, notes = save_cluster(obj)
        self.report({'INFO'}, f'Saved {short(files)}' if files else 'Nothing has changed')
        self.tell(notes)


def draw_map(layout, ground):
    # The cluster that is open in the middle of those round it, north up.
    there = {(each.jettison_ground.row, each.jettison_ground.column)
             for each in bpy.data.collections[COLLECTION].objects}
    grid = layout.grid_flow(row_major=True, columns=3, even_columns=True, align=True)
    for row in range(ground.row - 1, ground.row + 2):
        for column in range(ground.column - 1, ground.column + 2):
            if (row, column) not in there:
                grid.label(text='')
                continue
            button = grid.operator(
                'ground.open', text=name_of((row, column)), depress=(row, column) == (ground.row, ground.column))
            button.filepath, button.row, button.column, button.is_move = ground.path, row, column, True


class GROUND_PT_ground(bpy.types.Panel):
    bl_label = 'Ground'
    bl_space_type = 'VIEW_3D'
    bl_region_type = 'UI'
    bl_category = 'Ground'

    def draw(self, context):
        layout = self.layout
        layout.operator('ground.open', icon='FILE_FOLDER')
        obj = ground_object()
        if obj is None:
            return
        ground = obj.jettison_ground
        layout.operator('ground.save', icon='FILE_TICK')
        layout.separator()
        layout.label(text=f'{os.path.basename(ground.path)[:-len(TERRAIN)]}, {name_of((ground.row, ground.column))}')
        draw_map(layout, ground)
        layout.operator('ground.sculpt', icon='SCULPTMODE_HLT', depress=context.mode == 'SCULPT')
        laid = {material['material']: material for material in json.loads(ground.laid)}
        canvas = context.tool_settings.image_paint.canvas if context.mode == 'PAINT_TEXTURE' else None
        column = layout.column(align=True)
        column.label(text='Paint, the last over the others')
        for item in ground.materials:
            if item.name not in laid:
                continue
            rules = [f'{rule} {laid[item.name][rule][0]:g} to {laid[item.name][rule][1]:g}'
                     for rule in ('slope', 'height') if rule in laid[item.name]]
            column.operator(
                'ground.paint', text=' '.join([item.name, *(f'({rule})' for rule in rules)]), icon='BRUSH_DATA',
                depress=canvas is not None and canvas == item.mask).material = item.name
        layout.operator('ground.add_material', icon='ADD')
        for problem in filter(None, ground.unread.split('\n')):
            layout.label(text=problem, icon='ERROR')


class GROUND_PT_folders(bpy.types.Panel):
    bl_label = 'Folders'
    bl_parent_id = 'GROUND_PT_ground'
    bl_space_type = 'VIEW_3D'
    bl_region_type = 'UI'
    bl_options = {'DEFAULT_CLOSED'}

    def draw(self, context):
        preferences().draw_folders(self.layout.column())


class GroundPreferences(bpy.types.AddonPreferences):
    bl_idname = __name__

    library: bpy.props.StringProperty(
        name='Library', subtype='DIR_PATH', default=own_library(),
        description="Content with more materials than the terrain's own, as a build stages them together")
    live: bpy.props.StringProperty(
        name='Live', subtype='DIR_PATH',
        description='The tree a running cook watches, if that is a copy: a save is copied to it')
    ktx: bpy.props.StringProperty(
        name='ktx', subtype='FILE_PATH', description='The tool that reads KTX2 textures, if it is not on the PATH')

    def draw(self, context):
        self.draw_folders(self.layout)

    def draw_folders(self, layout):
        for name in ('library', 'live', 'ktx'):
            layout.prop(self, name)


@persistent
def keep_paint(_):
    # A .blend file saved keeps only the paint that is packed into it.
    obj = ground_object()
    for item in obj.jettison_ground.materials if obj else ():
        if item.mask and item.mask.is_dirty:
            item.mask.pack()


CLASSES = (
    GroundMaterial, Ground, GroundPreferences, GROUND_OT_open, GROUND_OT_sculpt, GROUND_OT_paint,
    GROUND_OT_add_material, GROUND_OT_save, GROUND_PT_ground, GROUND_PT_folders)


def register():
    for each in CLASSES:
        bpy.utils.register_class(each)
    bpy.types.Object.jettison_ground = bpy.props.PointerProperty(type=Ground)
    bpy.app.handlers.save_pre.append(keep_paint)


def unregister():
    bpy.app.handlers.save_pre.remove(keep_paint)
    del bpy.types.Object.jettison_ground
    for each in reversed(CLASSES):
        bpy.utils.unregister_class(each)
