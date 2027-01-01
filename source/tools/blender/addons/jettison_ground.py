# A Blender add-on to make ground in (docs/painting-ground.md, which says how it is installed and used, and
# docs/terrain.md, "Ground made in Blender"): it opens a cluster of a terrain as a grid to sculpt, with an image to paint for each material,
# draws the blend as the engine's ground program does (assets/shaders/include/ground.glsl), and writes back
# only the files that changed.
#
# The engine's axes are Y up and Z south, Blender's Z up and Y north, so (x, y, z) there is (x, -z, y) here. A
# cluster stands where it does in the game, and an image's first row is its northern edge.
#
# Roads are Bezier curves, a file of text each. The heights it reads and saves stay the ground's own: a road is
# shown by a modifier, from what is worked out here at each point as the cook does it (source/tools/cook/Roads.cpp).
import atexit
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
from mathutils import Matrix, Vector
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

# Where a terrain's paint of plants is, a folder a kind.
PLANTS = 'plants'

# Where its holes are marked, a texel a square, and what a collection of the models set into it is called.
HOLES = 'holes'
# Where the maps laid over the ground are, and how, if the terrain's file does not say (MapSettings, Terrain.h).
MAPS = 'over'
OVER = {'color': 1.0, 'normal': 1.0, 'green': 'up', 'edges': 'apart'}
# All of a picture, or of a cluster, down and across.
ALL = ((0.0, 1.0), (0.0, 1.0))
# The most texels a side of a cluster's maps, by what they are for: to paint on, to see, and to see of a neighbour.
# shortcut: a finer colour map is saved this fine once it is painted on. The cook gives a tile no more (kMostLaidTexels).
MOST_PAINTED = 4096
MOST_SHOWN = 2048
MOST_BESIDE = 512
# A square's texels of colour, along each side, where that is first painted.
COLOUR_TEXELS = 4
# What the brush first paints there, of dry grass, and how much lighter than it is a material may be made (kGroundMostTint,
# ground_blend.glsl).
DRY = (0.6, 0.5, 0.3)
MOST_LAID_TINT = 8.0
# The least a map is divided by how much it covers.
LEAST_COVER = 1.0e-6
LANDFORMS = 'Jettison landforms'

# The grey of the paint of a kind that grows by itself where that is left as it is (kAsItGrows, source/tools/cook/Plants.cpp).
AS_IT_GROWS = 128

# The tint of more of the kind of plant being painted and of less of it, and how much of the ground's colour each takes.
MORE_PLANTS = (0.35, 0.9, 0.05)
LESS_PLANTS = (0.9, 0.08, 0.03)
MOST_TINT = 0.6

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

# The curves' own collection, within the ground's, and the modifier that shows them.
ROADS = 'Jettison roads'

# The object of the bridges, and of what stands beside the roads.
BUILT = 'Jettison bridges'

# As the cook has them (kPiece and kVerge, source/tools/cook/Roads.cpp): the pieces a way is cut into in metres,
# and how far past its edge the ground is still the road's, in squares.
PIECE = 0.5
VERGE = 1.5

# How the ground goes into a tunnel's mouth (kMouthLevel, kMouthCut and kMostTunnelSide, source/tools/cook/Roads.h): so
# many squares in it is still the road's, the last of them cut away, and it is so many metres wider than the road at
# most. And how far under the road the wall over it goes, in metres (kMouthFoot, Roadside.cpp).
MOUTH_LEVEL = 3.0
MOUTH_CUT = 1.5
TUNNEL_SIDE = 1.0
MOUTH_FOOT = 1.0
# How far round the lining the wall stays clear of it at the back (kMouthGap there).
MOUTH_GAP = 0.1
# At how many places into a mouth the ground is looked at for the top of that wall, and how much of a bump in it is
# straight on, in square metres (kLooks and kStraight there).
LOOKS = 17
STRAIGHT = 0.05

# How far past its edge a strip is laid, in squares (kStripVerge).
STRIP_VERGE = 0.75

# ground.glsl's kRoadEndFade and kRoadCutBand.
END_FADE = 0.25
CUT_BAND = 0.1

# What a road's file leaves out (RoadSource and RoadNode), and what there is from a node to the next.
ROAD = {'shoulder': '', 'strip': '', 'repeat': 16.0, 'steepest': 8.0, 'mostBank': 8.0, 'closed': False}
MARKS = {'bridge': '', 'tunnel': '', 'left': [], 'right': []}
# Those of which a stretch has one, and one of them.
ONE = ('bridge', 'tunnel')
NODE = {'in': [0.0, 0.0], 'out': [0.0, 0.0], 'width': 8.0, 'bank': 0.0, 'shoulder': 8.0, **MARKS}

# The folders of the kinds of them and of plants, a file each (source/tools/cook/Roadside.h and Plants.h).
KINDS = {'bridge': 'bridges', 'tunnel': 'tunnels', 'left': 'roadside', 'right': 'roadside', PLANTS: PLANTS}

# A point of a curve has no room for the marks of what follows it, but its tilt is the same a whole turn on: how
# many turns says which of the marks in its road's list are its own. This way Blender's own undo, copying and
# deleting of points take them along. So many turns either way leave the bank its thousandth of a degree.
# shortcut: a node Blender puts between two whose turns differ by an even number has the marks half-way between
# them in the list, to be ticked again. Give points a field of their own when Blender's curves have one.
MOST_TURNS = 16
MOST_BANK = math.radians(45.0)

# What single precision may make of a bank with those turns, and more.
BANK_SLACK = 1.0e-4

# What is built along the roads as it is shown: the height of a stake for a post, and of a line for a kerb.
STAKE = 1.0
KERB = 0.2
# How far a tunnel's road is over the ground that goes on into its mouth (kDeckLift, Roadside.cpp).
DECK_LIFT = 0.03

# A road newly made: how long, and of what.
NEW_LENGTH = 40.0
NEW_ROAD = {'material': 'tarmac', 'shoulder': 'gravel', 'strip': 'road-strip'}

# The least a curve's point keeps of a shoulder (its Goal Weight), which stands for none.
LEAST_SHOULDER = 0.01

# How near a node's handles are to what Blender would give it to be left to Blender, in metres.
HANDLE_SLACK = 2.0e-3

# How a mesh's points are told that there is no road there.
NOWHERE = -1.0e3

# How far a point may be from its place on the grid, as a share of a square, and count as on it.
STRAY = 1.0e-3

# An exported tile's numbers: World Machine's _x0_y0, and Gaea's _y0_x0, padded or not.
NUMBERED = r'[_-](?:x(?P<x>\d+)[_-]y(?P<y>\d+)|y(?P<down>\d+)[_-]x(?P<across>\d+))(?!\d)'
# How many of two pictures' samples along a join have to be the same to be shared: two programs' last bits may differ.
SAME = 0.9
# Of a cluster's samples, those that the next one has too, by how many rows or columns on that is.
SHARED = {-1: slice(0, 1), 0: slice(None), 1: slice(-1, None)}
# Square pictures of samples of 16 bits, the low byte first, and nothing else.
RAW = ('.r16', '.raw')
# How much of a slope a normal map has to follow, as the cook has it (kFollowed, source/tools/cook/GroundMaps.cpp).
FOLLOWED = 0.3
# The least a ground has to lean to tell, as a variance of its normal (kLeastLean there).
LEAST_LEAN = 1.0e-3
# How much nearer than the other way two pictures' edges have to be, to say that they meet so.
MEETING = 0.5


class GroundError(Exception):
    pass


def scalar(text):
    text = text.strip()
    if text.startswith('['):
        return [scalar(value) for value in text[1:-1].split(',') if value.strip()]
    if text.startswith('{'):
        return pairs(text[1:-1])
    if text in ('true', 'false'):
        return text == 'true'
    try:
        return float(text)
    except ValueError:
        return text.strip('"\'')


def pairs(text):
    return {key: scalar(value) for key, value in re.findall(r'(\w+): *(\[[^\]]*\]|[^,]+)', text)}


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
            into.update(pairs(braces))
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
        self.roads = os.path.join(self.root, 'defs', 'roads', os.path.basename(self.folder))
        source = read_yaml(self.path)
        try:
            self.lowest, self.highest = source['lowest'], source['highest']
            # The cook's own defaults (TerrainSource), for what the file leaves out.
            self.spacing = source.get('spacing', 1.0)
            self.tile = int(source.get('squares', 256))
            self.squares = self.tile * int(source.get('tiles', 4))
            self.materials = source['materials']
            self.names = [material['material'] for material in self.materials]
            self.plants = source.get('plants', [])
            self.over = {**OVER, **source.get('over', {})}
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

    def road_files(self):
        names = sorted(os.listdir(self.roads)) if os.path.isdir(self.roads) else []
        return [os.path.join(self.roads, name) for name in names if name.endswith('.yaml')]

    def files(self):
        # All there are: its own, its heights and paint, its roads, and the kinds of what those have.
        pictures = [os.path.join(folder, name) for folder, _, names in os.walk(self.folder)
                    for name in names if name.endswith('.png')]
        of_roads = [kind_file(self.root, mark, name) for mark in (*ONE, 'left')
                    for name in kinds(self.root, mark)]
        return [self.path, *pictures, *self.road_files(), *of_roads]

    def heights_file(self, place):
        return os.path.join(self.folder, f'{name_of(place)}.png')

    def paint_file(self, material, place):
        return os.path.join(self.folder, material, f'{name_of(place)}.png')

    def map_file(self, reach, what):
        return os.path.join(self.folder, MAPS, f'{reach}-{what}.png')

    def maps_on(self, cluster, what):
        # The files of the maps on a cluster, the whole ground's, its own and its tiles', each with where on it they lie
        # and what part of theirs that is, down and across, in shares.
        many, clusters = self.squares // self.tile, self.clusters()
        part = []
        for axis in (0, 1):
            first = min(each[axis] for each in clusters)
            count = max(each[axis] for each in clusters) + 1 - first
            part.append(((cluster[axis] - first) / count, (cluster[axis] + 1 - first) / count))
        tiles = {}
        for row in range(many):
            for column in range(many):
                name = name_of((cluster[0] * many + row, cluster[1] * many + column))
                tiles[self.map_file(f'tiles/{name}', what)] = (
                    ((row / many, (row + 1) / many), (column / many, (column + 1) / many)), ALL)
        return ({self.map_file('whole', what): (ALL, part)},
                {self.map_file(f'clusters/{name_of(cluster)}', what): (ALL, ALL)}, tiles)

    def painted_maps(self, cluster):
        # Of its colour, those the brush is for: its tiles' where one has any, which lie over its own, and else that.
        _, own, tiles = self.maps_on(cluster, 'color')
        return tiles if any(map(os.path.exists, tiles)) else own

    def metres(self, samples):
        # In single precision, as a mesh's points are.
        step = (self.highest - self.lowest) / WHOLE_HEIGHT
        return (self.lowest + samples.astype(np.float64) * step).astype(np.float32)

    def read_heights(self, place):
        return read_png(self.heights_file(place), self.squares + 1, 'uint16')

    def read_paint(self, material, place, unpainted=0):
        path = self.paint_file(material, place)
        side = self.squares * (1 if material == HOLES else PAINT_TEXELS)
        return read_png(path, side, 'uint8') if os.path.exists(path) else np.full((side, side), unpainted, np.uint8)

    def unpainted(self, plant):
        # The grey of its paint where nothing is painted: one that names a material grows there by itself.
        try:
            return AS_IT_GROWS if read_yaml(kind_file(self.root, PLANTS, plant)).get('material') else 0
        except FileNotFoundError as error:
            raise GroundError(f'there is no kind of plant {plant}, a file of defs/{PLANTS}') from error


def kind_file(root, mark, name):
    return os.path.join(root, 'defs', KINDS[mark], f'{name}.yaml')


def kinds(root, mark):
    # The names of the bridges there are, of what may stand beside a road, or of the plants.
    folder = os.path.dirname(kind_file(root, mark, ''))
    names = sorted(os.listdir(folder)) if os.path.isdir(folder) else []
    return [name[:-len('.yaml')] for name in names if name.endswith('.yaml')]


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
    # Files by their paths: an image, text, bytes, what gives one of those when it is its turn, or None for one to be
    # taken away. Each is whole on the disk before any takes its place, so a full disk or a crash leaves what there was.
    try:
        for path, content in files.items():
            if content is None:
                continue
            os.makedirs(os.path.dirname(path), exist_ok=True)
            if callable(content):
                content = content()
            if isinstance(content, bytes):
                with open(beside(path), 'wb') as file:
                    file.write(content)
            elif isinstance(content, str):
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


def with_plants(text, names):
    # A terrain's text with kinds of plant added to the end of its list, and nothing else touched.
    listed = re.search(r'^plants: *\[([^\]]*)\]', text, re.MULTILINE)
    if listed is None:
        return f'{text.rstrip()}\nplants: [{", ".join(names)}]\n'
    every = [name.strip() for name in listed[1].split(',') if name.strip()] + names
    return f'{text[:listed.start()]}plants: [{", ".join(every)}]{text[listed.end():]}'


def with_over(text, settings):
    # A terrain's text with how the maps over it are laid, and nothing else touched.
    laid = re.search(r'^over: *\{([^}\n]*)\}', text, re.MULTILINE)
    if laid is None and re.search('^over:', text, re.MULTILINE):
        raise GroundError(f"write the terrain file's 'over' on one line, as over: {{edges: {OVER['edges']}}}")
    was = pairs(laid[1]) if laid else {}
    line = ', '.join(f'{key}: {value:g}' if isinstance(value, float) else f'{key}: {value}'
                     for key, value in {**was, **settings}.items())
    return (f'{text[:laid.start()]}over: {{{line}}}{text[laid.end():]}' if laid
            else f'{text.rstrip()}\nover: {{{line}}}\n')


def exported(path):
    # The pictures of the export that one is of, by their place across and down as their names number them, from nought:
    # all in its folder that are named as it is but for the numbers. One with none is a picture of the whole ground.
    folder, name = os.path.split(path)
    numbers = list(re.finditer(NUMBERED, name, re.IGNORECASE))
    if not numbers:
        return {None: path}
    alike = re.escape(name[:numbers[-1].start()]) + NUMBERED + re.escape(name[numbers[-1].end():])
    found = {}
    for other in sorted(os.listdir(folder)):
        if match := re.fullmatch(alike, other, re.IGNORECASE):
            at = (int(match['x'] or match['across']), int(match['y'] or match['down']))
            if at in found:
                raise GroundError(f'{os.path.basename(found[at])} and {other} are one tile twice')
            found[at] = os.path.join(folder, other)
    # A tool counts from one or from nought.
    first = 0 if any(0 in at for at in found) else 1
    return {(across - first, down - first): each for (across, down), each in found.items()}


def read_tile(path, is_grey):
    # A picture's samples, rows first: of 8 or 16 bits, or floats from nought to one.
    if path.lower().endswith(RAW):
        samples = np.fromfile(path, '<u2')
        side = math.isqrt(len(samples))
        if not is_grey or side < 2 or os.path.getsize(path) != side * side * 2:
            raise GroundError(f'{path}: a raw file is taken for heights or paint, square and of 16 bits a sample')
        pixels = samples.astype(np.uint16).reshape(side, side, 1)
    else:
        pixels, _ = read_image(path)
    if is_grey:
        if (pixels[..., :3] != pixels[..., :1]).any():
            raise GroundError(f'{path}: it is in colour, and heights and paint are grey')
        pixels = pixels[..., :1]
    elif pixels.shape[2] < 3:
        raise GroundError(f'{path}: it is grey, and a colour or a normal map is not')
    return pixels


def shares_of(pixels):
    # As shares of one, as finely as any of them is told apart.
    return pixels.astype(np.float32) / np.float32(np.iinfo(pixels.dtype).max if pixels.dtype.kind == 'u' else 1)


def sampled(shares, size, is_shared, on_corners):
    # A picture at so many places down and across: on the corners of squares, or in the middle of as many texels, the
    # mean of what each covers. Its own samples are shared with the next ones along its edges, or lie half a step in.
    for axis, count in enumerate(size):
        many = shares.shape[axis]
        finer = 1 if on_corners else max(1, math.ceil(many / count))
        at = np.linspace(0, 1, count) if on_corners else (np.arange(count * finer) + 0.5) / (count * finer)
        at = np.clip(at * (many - 1) if is_shared else at * many - 0.5, 0, many - 1)
        low = np.minimum(at.astype(int), many - 2)
        part = (at - low).astype(np.float32).reshape([-1 if each == axis else 1 for each in range(3)])
        shares = np.take(shares, low, axis) * (1 - part) + np.take(shares, low + 1, axis) * part
        if finer > 1:
            shares = np.add.reduceat(shares, np.arange(0, count * finer, finer), axis) / finer
    return shares


class Export:
    # An export's pictures, each by the row and column it is over, in tiles or in clusters, and how they lie.
    # Or one picture over one cluster, if that is given.
    def __init__(self, terrain, path, is_grey, is_tile, grows_north, cluster=None):
        self.terrain, self.path, self.is_grey, self.notes = terrain, path, is_grey, []
        self.reach = terrain.tile if is_tile else terrain.squares
        self.many = many = terrain.squares // self.reach
        self.is_turned = False
        pictures = {None: path} if cluster else exported(path)
        self.is_whole = None in pictures and not cluster
        if cluster:
            self.corner, self.size, self.span, self.places = cluster, [1, 1], [self.reach] * 2, {cluster: path}
        else:
            self.place(pictures, grows_north)
        edges = {}
        for place, each in self.places.items():
            pixels = self.read(each)
            if edges and (pixels.shape, pixels.dtype) != (self.shape, self.kind):
                raise GroundError(f'{each}: it is not of the size, channels and bits of the others')
            self.shape, self.kind = pixels.shape, pixels.dtype
            shares = shares_of(pixels)
            # Its edges, north, south, west and east, and the samples next to those.
            edges[place] = [each.copy() for each in (
                shares[:2], shares[:-3:-1], shares[:, :2].swapaxes(0, 1), shares[:, :-3:-1].swapaxes(0, 1))]
        self.look_at_joins(edges)
        there = {(row // many, column // many) for row, column in self.places}
        if self.is_whole:
            there = {(self.corner[0] // many + row, self.corner[1] // many + column)
                     for row in range(self.size[0] // many) for column in range(self.size[1] // many)}
        self.clusters = sorted(there)

    def place(self, pictures, grows_north):
        # The ground goes as far as it does, or, where there is none yet, as far as the export, its middle at the origin.
        many, clusters = self.many, self.terrain.clusters()
        whole = pictures.get(None)
        if self.is_whole:
            count = max(1, max(read_tile(whole, self.is_grey).shape[:2]) // self.terrain.squares) * many
            size = [count, count]
        else:
            size = [math.ceil((max(at[axis] for at in pictures) + 1) / many) * many for axis in (1, 0)]
        if clusters:
            corner = [min(each[axis] for each in clusters) * many for axis in (0, 1)]
            room = [(max(each[axis] for each in clusters) + 1) * many - corner[axis] for axis in (0, 1)]
            if not whole and (size[0] > room[0] or size[1] > room[1]):
                raise GroundError(f'{self.path}: its tiles go {size[1]} across and {size[0]} down, and the terrain has '
                                  f'room for {room[1]} and {room[0]}. Is each over a tile, or over a cluster?')
            size = room
        else:
            corner = [-(count // many // 2) * many for count in size]
        self.corner, self.size = corner, size
        self.span = [count * self.reach for count in size] if whole else [self.reach] * 2
        self.places = {tuple(corner): whole} if whole else {
            (corner[0] + (size[0] - 1 - down if grows_north else down), corner[1] + across): each
            for (across, down), each in pictures.items()}

    def look_at_joins(self, edges):
        # Which way up each picture is by itself, since a tool may turn every one over: by which of its edges meets the
        # next one's. And whether two that meet have the same samples there.
        upright, turned = 0.0, 0.0
        for (row, column), own in edges.items():
            if below := edges.get((row + 1, column)):
                upright += np.abs(own[1][0] - below[0][0]).mean()
                turned += np.abs(own[0][0] - below[1][0]).mean()
        self.is_turned = turned < upright * MEETING
        if self.is_turned:
            edges = {place: (own[1], own[0], own[2][:, ::-1], own[3][:, ::-1]) for place, own in edges.items()}
            self.notes.append('each tile was upside down, and was turned')
        elif turned > 0 and turned * MEETING < upright:
            self.notes.append('the tiles do not meet along their edges. Are they of one build, and do their numbers '
                              'grow northwards as was said?')
        step = 1.5 / (np.iinfo(self.kind).max if self.kind.kind == 'u' else WHOLE_HEIGHT)
        joins = [(own[ours], edges[other][theirs]) for (row, column), own in edges.items()
                 for other, ours, theirs in (((row + 1, column), 1, 0), ((row, column + 1), 3, 2)) if other in edges]
        are_near = all(np.abs(ours[0] - theirs[0]).max() <= step for ours, theirs in joins)
        # Where a picture is flat across a join, that they are alike says nothing.
        alike = [ours[0] == theirs[0] for ours, theirs in joins]
        says = np.concatenate([each[ours[0] != ours[1]] for each, (ours, _) in zip(alike, joins)] or [np.empty(0, bool)])
        self.are_edges_same = are_near and bool(says.mean() > SAME) if says.size or not are_near else None
        # An odd number of samples can only be on both edges, as the cook has it.
        same = self.terrain.over['edges'] == 'shared' if self.are_edges_same is None else self.are_edges_same
        self.is_shared = self.shape[0] % 2 == 1 or same

    def read(self, path):
        pixels = read_tile(path, self.is_grey)
        return pixels[::-1] if self.is_turned else pixels

    def window(self, place, span, samples):
        # Where that much ground is in a grid of all of it, of so many samples a square, and one more if they are on its corners.
        more = 1 if samples == 1 else 0
        at = [(place[axis] - self.corner[axis]) * self.reach * samples for axis in (0, 1)]
        return tuple(slice(at[axis], at[axis] + span[axis] * samples + more) for axis in (0, 1))

    def of_cluster(self, cluster, samples):
        return self.window([each * self.many for each in cluster], [self.terrain.squares] * 2, samples)


def heights_from(terrain, export):
    # shortcut: all the ground is held at once, 1.3 GB at 16 km square. Go a row of clusters at a time when one is larger.
    side = [count * export.reach + 1 for count in export.size]
    total, count = np.zeros(side, np.float32), np.zeros(side, np.uint8)
    for place, path in export.places.items():
        window = export.window(place, export.span, 1)
        total[window] += sampled(shares_of(export.read(path)), [each + 1 for each in export.span],
                                 export.is_shared, True)[..., 0]
        count[window] += 1
    if total.min() < 0 or (total > count + 1.0e-4).any():
        export.notes.append('some heights are outside nought to one, and were cut off there')
    files, others = {}, set(terrain.clusters()) - set(export.clusters)
    for cluster in export.clusters:
        window = export.of_cluster(cluster, 1)
        if not count[window].all():
            raise GroundError(f'{export.path}: there is no tile for a part of the cluster {name_of(cluster)}')
        samples = np.round(np.clip(total[window] / count[window], 0, 1) * WHOLE_HEIGHT).astype(np.uint16)
        # The ground beside it that stays keeps the samples they share.
        for other in others:
            down, right = other[0] - cluster[0], other[1] - cluster[1]
            if abs(down) <= 1 and abs(right) <= 1:
                samples[SHARED[down], SHARED[right]] = terrain.read_heights(other)[SHARED[-down], SHARED[-right]]
        files[terrain.heights_file(cluster)] = samples
    if export.kind == np.uint8:
        export.notes.append('these heights are of 8 bits, which are steps of '
                            f'{(terrain.highest - terrain.lowest) / 255:.2g} m. Export them of 16')
    return files


def paint_from(terrain, export, material):
    if material not in terrain.names:
        raise GroundError(f'of which material is this the paint? The terrain has {", ".join(terrain.names)}')
    paints = np.zeros([count * export.reach * PAINT_TEXELS for count in export.size], np.uint8)
    for cluster in export.clusters:
        paints[export.of_cluster(cluster, PAINT_TEXELS)] = terrain.read_paint(material, cluster)
    for place, path in export.places.items():
        shares = sampled(shares_of(export.read(path)), [each * PAINT_TEXELS for each in export.span],
                         export.is_shared, False)[..., 0]
        paints[export.window(place, export.span, PAINT_TEXELS)] = np.round(np.clip(shares, 0, 1) * 255)
    files = {}
    for cluster in export.clusters:
        path, paint = terrain.paint_file(material, cluster), paints[export.of_cluster(cluster, PAINT_TEXELS)]
        if paint.any():
            files[path] = paint
        elif os.path.exists(path):
            files[path] = None
    return files


def green_of(terrain, export):
    # Which way a normal map's green runs, by how much it turns as the ground does, or None if that does not say.
    ground = np.empty([count * export.reach + 1 for count in export.size], np.float32)
    for cluster in export.clusters:
        ground[export.of_cluster(cluster, 1)] = terrain.metres(terrain.read_heights(cluster))
    sums = np.zeros((2, 5))
    for place, path in export.places.items():
        ways = sampled(shares_of(export.read(path))[..., :3], export.span, export.is_shared, False) * 2 - 1
        heights = ground[export.window(place, export.span, 1)]
        # Of each square, from its middle: how far the ground leans to the east and to the north.
        down = (heights[1:, :-1] + heights[1:, 1:] - heights[:-1, :-1] - heights[:-1, 1:]) / (2 * terrain.spacing)
        across = (heights[:-1, 1:] + heights[1:, 1:] - heights[:-1, :-1] - heights[1:, :-1]) / (2 * terrain.spacing)
        length = np.sqrt(1 + down ** 2 + across ** 2)
        for axis, leans in enumerate((-across / length, down / length)):
            way = ways[..., axis]
            sums[axis] += [np.sum(each, dtype=np.float64) for each in (np.ones_like(way), leans, way, leans ** 2, leans * way)]
    turns = []
    for count, leans, way, squares, both in sums:
        varies = squares / count - (leans / count) ** 2
        turns.append((both / count - leans * way / count ** 2) / varies if varies > LEAST_LEAN else None)
    known = [turn for turn in turns if turn is not None]
    if turns[0] is not None and turns[0] < -FOLLOWED:
        export.notes.append('its red falls where the ground faces east: it is mirrored, or its red runs the other way')
    elif known and max(map(abs, known)) < FOLLOWED:
        export.notes.append("it does not follow the ground's slopes, which would be lit as if they were flat. Export the "
                            'normals of the whole ground, and not of its detail alone')
    if turns[1] is None or abs(turns[1]) < FOLLOWED:
        return None
    return 'up' if turns[1] > 0 else 'down'


def maps_from(terrain, export, what):
    if missing := [cluster for cluster in export.clusters if cluster not in terrain.clusters()]:
        raise GroundError(f'{export.path}: it is over {name_of(missing[0])}, of which the terrain has no heights. Import those first')
    if what == 'color' and export.kind.kind != 'u':
        raise GroundError(f'{export.path}: a colour map is of 8 or 16 bits, in sRGB, and this is of floats')

    def content(path):
        if path.lower().endswith('.png') and not export.is_turned:
            with open(path, 'rb') as file:
                return file.read()
        pixels = export.read(path)
        return pixels if pixels.dtype.kind == 'u' else np.round(np.clip(pixels, 0, 1) * WHOLE_HEIGHT).astype(np.uint16)

    files = {}
    for place, path in export.places.items():
        reach = 'whole' if export.is_whole else f"{'tiles' if export.many > 1 else 'clusters'}/{name_of(place)}"
        files[terrain.map_file(reach, what)] = functools.partial(content, path)
    settings = {}
    if export.shape[0] % 2 == 0 and export.are_edges_same is not None:
        settings['edges'] = 'shared' if export.are_edges_same else 'apart'
    if what == 'normal' and (green := green_of(terrain, export)):
        settings['green'] = green
    settings = {key: value for key, value in settings.items() if terrain.over[key] != value}
    if settings:
        with open(terrain.path, encoding='utf-8', newline='') as file:
            files[terrain.path] = with_over(file.read(), settings)
        export.notes.append(f"wrote {', '.join(f'{key}: {value}' for key, value in settings.items())} to the terrain's "
                            "file, for all the maps over it")
    return files


def to_linear(shares):
    return np.where(shares <= 0.04045, shares / 12.92, ((shares + 0.055) / 1.055) ** 2.4).astype(np.float32)


def from_linear(values):
    return np.where(values <= 0.0031308, values * 12.92, 1.055 * values ** (1 / 2.4) - 0.055)


def laid_of(pixels, what, green):
    # A map's texels as they are laid: linear colour, or the way it faces, times how much it covers, and that.
    whole = np.iinfo(pixels.dtype).max
    laid = np.ones((*pixels.shape[:2], 4), np.float32)
    if pixels.shape[2] == 4:
        laid[..., 3] = pixels[..., 3] / np.float32(whole)
    if what == 'color':
        laid[..., :3] = to_linear(shares_of(pixels[..., :3]))
    else:
        middle = (whole + 1) // 2
        laid[..., :3] = (pixels[..., :3].astype(np.float32) - middle) / (whole - middle)
        if green == 'down':
            laid[..., 1] *= -1
    laid[..., :3] *= laid[..., 3:]
    return laid


def picture_of(terrain, maps, what, most, read=read_image):
    # What those lay on a cluster, each over those before it, as an image of at most so many texels a side: the colour, or
    # the way it faces times how much it covers, about the byte 128, and in its alpha that. None if there are none of them.
    # Not how the cook fades them out beside ground that has none.
    found = []
    for path, (where, part) in maps.items():
        if not os.path.exists(path):
            continue
        pixels, _ = read(path)
        if pixels.shape[2] < 3 or pixels.dtype.kind != 'u':
            raise GroundError(f'{path}: a map over the ground is in colour, of 8 or 16 bits')
        for axis, (low, high) in enumerate(part):
            pixels = np.moveaxis(pixels, axis, 0)
            first = min(int(low * len(pixels)), len(pixels) - 2)
            pixels = np.moveaxis(pixels[first:max(math.ceil(high * len(pixels)), first + 2)], 0, axis)
        found.append((where, pixels))
    if not found:
        return None
    side = min(most, max(round(max(pixels.shape[:2]) / (where[0][1] - where[0][0])) for where, pixels in found))
    laid = np.zeros((side, side, 4), np.float32)
    for where, pixels in found:
        window = window_of(where, side)
        size = [each.stop - each.start for each in window]
        texels = laid_of(pixels, what, terrain.over['green'])
        if texels.shape[:2] != tuple(size):
            texels = sampled(texels, size, pixels.shape[0] % 2 == 1 or terrain.over['edges'] == 'shared', False)
        laid[window] = texels + laid[window] * (1 - texels[..., 3:])
    if what == 'color':
        laid[..., :3] = from_linear(laid[..., :3] / np.maximum(laid[..., 3:], LEAST_COVER)) * 255
    else:
        laid[..., :3] = laid[..., :3] * 127 + 128
    laid[..., 3] *= 255
    return np.round(np.clip(laid, 0, 255)).astype(np.uint8)


def window_of(where, side):
    return tuple(slice(round(low * side), round(high * side)) for low, high in where)


def copy_live(terrain, live):
    # The terrain's files, as they now are, into the tree a running cook watches, where that is not the source. Its
    # paint and roads that the source has no longer are taken away there.
    if not os.path.exists(os.path.join(live, 'terrain', os.path.basename(terrain.path))):
        raise GroundError(f'the live folder {live} has no terrain/{os.path.basename(terrain.path)}')
    if os.path.samefile(terrain.root, live):
        return
    paths = [os.path.relpath(path, terrain.root) for path in terrain.files()]
    for path in paths:
        original, copy = os.path.join(terrain.root, path), os.path.join(live, path)
        if os.path.exists(copy) and filecmp.cmp(original, copy, shallow=False):
            continue
        os.makedirs(os.path.dirname(copy), exist_ok=True)
        shutil.copyfile(original, beside(copy))
        os.replace(beside(copy), copy)
    shown = Terrain(os.path.join(live, os.path.relpath(terrain.path, terrain.root)))
    for path in shown.files():
        if os.path.relpath(path, shown.root) not in paths:
            os.remove(path)


# The game and the cook that Show in Game has started, and what is wrong with the last game there was.
running = []
stopped = []


def built_game(terrain):
    # The game the terrain is of, its built program and the source tree its build cooks, by where a build of this
    # project puts them. The debug build, since no other looks for files that have changed while it runs.
    assets = terrain.root
    checkout = os.path.dirname(assets)
    while not os.path.isdir(os.path.join(checkout, 'build')):
        checkout, last = os.path.dirname(checkout), checkout
        if checkout == last:
            break
    inside = os.path.relpath(os.path.dirname(assets), checkout)
    build = os.path.join(checkout, 'build', 'clang-debug')
    folder = os.path.join(build, inside)
    game = os.path.join(folder, os.path.basename(inside))
    cook = os.path.join(build, 'source', 'tools', 'cook', 'jettison_cook')
    if not all(map(os.path.exists, (game, cook, os.path.join(folder, 'assets-source')))):
        raise GroundError(f'no game built for debugging was found in {folder}: build clang-debug, or have it built')
    return checkout, game, cook, folder


def show_in_game(terrain):
    # Cooks the ground as it is saved, then starts the game and a cook that watches for the next save.
    checkout, game, cook, folder = built_game(terrain)
    source, cooked = os.path.join(folder, 'assets-source'), os.path.join(folder, 'assets')
    copy_live(terrain, source)
    # In the project's own shell, whose libraries the game needs, however Blender was started.
    direnv = shutil.which('direnv')
    shell = [direnv, 'exec', checkout] if direnv else []
    done = subprocess.run([*shell, cook, source, cooked], cwd=checkout, capture_output=True, text=True)
    if done.returncode != 0:
        said = [line for line in (done.stdout + done.stderr).splitlines() if '[error]' in line]
        raise GroundError(f'the ground could not be cooked: {" ".join(said) or f"exit code {done.returncode}"}')
    stop_game()
    stopped.clear()
    running.extend(subprocess.Popen([*shell, *command], cwd=checkout)
                   for command in ([game], [cook, source, cooked, '--watch']))
    if not bpy.app.timers.is_registered(follow_game):
        bpy.app.timers.register(follow_game, first_interval=1.0)
    return source


def stop_game():
    for process in running:
        process.terminate()
    for process in running:
        try:
            process.wait(timeout=5.0)
        except subprocess.TimeoutExpired:
            process.kill()
    running.clear()


def follow_game():
    # The cook goes when the game has been closed. Asked for again each second until then.
    if running and running[0].poll() is None:
        return 1.0
    if running and running[0].returncode != 0:
        stopped.append('the game stopped by itself: the terminal Blender was started from says why')
    stop_game()
    return None


def material_files(roots):
    # Each material's file and the content roots its textures are sought in, by name; of two alike the first root's.
    found = {}
    for root in roots:
        for folder, _, names in os.walk(os.path.join(root, 'materials')):
            for name in sorted(names):
                if name.endswith(MATERIAL):
                    found.setdefault(name[:-len(MATERIAL)], (os.path.join(folder, name), tuple(roots)))
    return found


def file_in(roots, path):
    # A content's path in the first root that has it, or where the first would.
    files = [os.path.join(root, path) for root in roots]
    return next(filter(os.path.exists, files), files[0])


class Layer:
    # How a material is laid, as the cook reads it (ReadGroundLayer), and its images for Blender.
    def __init__(self, path, roots):
        source = read_yaml(path)
        values = {each['name']: each['value'] for each in source.get('parameters', []) if 'value' in each}
        self.repeat, self.relief = values.get('ground', [0.0, 0.0])[:2]
        self.roughness = values.get('metallicRoughness', [0.0, 1.0])[1]
        self.normal_scale = values.get('normalScale', [1.0])[0]
        self.tint = values.get('baseColor', [1.0, 1.0, 1.0])[:3]
        self.maps = {each['slot']: file_in(roots, each['path'])
                     for each in source.get('textures', []) if 'path' in each}
        self.cut = values.get('alphaTest', [0.0])[0]
        self.can_be_laid = source.get('program') == 'mesh' and self.repeat > 0.0

    def mean(self, ktx):
        # Of its colour, in linear light, as it is tinted: what a map over it tints it by (LaidTint, ground_blend.glsl).
        pixels, _ = read_image(prepared(self.maps['baseColor'], ktx))
        step = max(1, len(pixels) // MOST_TEXELS)
        return to_linear(shares_of(pixels[::step, ::step, :3])).mean((0, 1), dtype=np.float64) * self.tint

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


def read_road(path):
    # A road's file, whole.
    road = {**ROAD, **read_yaml(path)}
    try:
        road['nodes'] = [{**NODE, **node} for node in road['nodes']]
        if len(road['nodes']) < 2 or not road['material']:
            raise ValueError('two nodes')
        for node in road['nodes']:
            _, _, _, _ = *node['place'], float(node['width'])
    except (KeyError, TypeError, ValueError) as error:
        raise GroundError(f'{path}: a road needs {error}') from error
    return road


def number(value):
    # To a millimetre.
    text = f'{value:.3f}'.rstrip('0').rstrip('.')
    return '0' if text == '-0' else text


def road_text(road):
    lines = ['version: 1', f"material: {road['material']}"]
    lines += [f'{key}: {road[key]}' for key in ('shoulder', 'strip') if road[key]]
    lines += [f'{key}: {number(road[key])}' for key in ('repeat', 'steepest', 'mostBank')]
    lines += ['closed: true'] if road['closed'] else []
    lines.append('nodes:')
    for node in road['nodes']:
        values = (f'{key}: [{", ".join(map(number, node[key]))}]' for key in ('place', 'in', 'out'))
        marks = [f'{key}: {node[key]}' for key in ONE if node[key]]
        marks += [f'{key}: [{", ".join(node[key])}]' for key in ('left', 'right') if node[key]]
        lines.append('  - {' + ', '.join(
            [*values, *(f'{key}: {number(node[key])}' for key in ('width', 'bank', 'shoulder')), *marks]) + '}')
    return '\n'.join(lines) + '\n'


def nodes_of(road):
    # What a road's way is worked out from, as something that can be kept by.
    return tuple((*node['place'], *node['in'], *node['out'], node['width'], node['bank'], node['shoulder'],
                  next((key for key in ONE if node[key]), '')) for node in road['nodes']), road['closed']


def runs_of(road, has):
    # The longest runs of stretches whose first nodes have what is asked, each by its first node and how many it is
    # (RunsOf).
    nodes, closed = road['nodes'], road['closed']
    count = len(nodes) - (not closed)
    start = next((node for node in range(count) if not has(nodes[node])), None) if closed else 0
    if start is None:
        return [(0, count)]
    runs, goes_on = [], False
    for index in range(count):
        node = (start + index) % count
        here = has(nodes[node])
        if here and goes_on:
            runs[-1] = runs[-1][0], runs[-1][1] + 1
        elif here:
            runs.append((node, 1))
        goes_on = here
    return runs


def eased(share):
    return share * share * (3.0 - 2.0 * share)


class Way:
    # A road's way, as the cook works it out (Roads::Roads): straight pieces of its curve, and at each node how far
    # along it is, its height, width, bank and shoulder, and how fast each of those changes there.
    def __init__(self, nodes, closed):
        built = [node[-1] for node in nodes]
        nodes = np.array([node[:-1] for node in nodes], np.float64)
        self.closed, count = closed, len(nodes)
        if closed:
            nodes = np.concatenate((nodes, nodes[:1]))
        plan = nodes[:, [0, 2]]
        points, owners = [plan[:1]], []
        for node in range(len(nodes) - 1):
            a, d = plan[node], plan[node + 1]
            b, c = a + nodes[node, 5:7], d + nodes[node + 1, 3:5]
            most = np.linalg.norm(b - a) + np.linalg.norm(c - b) + np.linalg.norm(d - c)
            pieces = max(1, math.ceil(most / PIECE))
            t = np.arange(1, pieces + 1)[:, None] / pieces
            u = 1.0 - t
            points.append(a * (u * u * u) + b * (3.0 * u * u * t) + c * (3.0 * u * t * t) + d * (t * t * t))
            owners.append(np.full(pieces, node))
        points = np.concatenate(points)
        steps = np.diff(points, axis=0)
        lengths = np.linalg.norm(steps, axis=1)
        keep = lengths > 0.0
        self.node = np.concatenate(owners)[keep]
        self.start, self.length = points[:-1][keep], lengths[keep]
        self.heading = steps[keep] / self.length[:, None]
        ends = np.cumsum(self.length)
        self.along = np.concatenate(([0.0], ends[:-1]))
        self.stops = np.zeros(len(nodes))
        for node in range(1, len(nodes)):
            here = np.flatnonzero(self.node == node - 1)
            if not len(here):
                raise GroundError(f'its nodes {node} and {node % count + 1} are at one place')
            self.stops[node] = ends[here[-1]]
        self.values = nodes[:, [1, 7, 8, 9]]
        between = np.diff(self.values, axis=0) / np.diff(self.stops)[:, None]
        before, after = between[:-1], between[1:]
        same = before * after > 0.0
        inner = np.where(same, 2.0 * before * after / np.where(same, before + after, 1.0), 0.0)
        self.rates = np.concatenate((between[:1], inner, between[-1:]))
        if closed:
            before, after = between[-1], between[0]
            same = before * after > 0.0
            self.rates[[0, -1]] = np.where(same, 2.0 * before * after / np.where(same, before + after, 1.0), 0.0)
        # Where along it each of its bridges and its tunnels begins and ends, past its length for one over a ring's
        # first node.
        self.built = {}
        for kind in ONE:
            runs = runs_of({'nodes': built, 'closed': closed}, lambda here: here == kind)
            if closed and runs and runs[0][1] == count:
                raise GroundError(f'a ring cannot be a {kind} all the way round')
            self.built[kind] = [(self.stops[node], self.stops[node + many] if node + many <= len(self.stops) - 1 else
                                 self.stops[-1] + self.stops[node + many - count]) for node, many in runs]

    def on(self, kind, along):
        # How far places along it are from the nearer end of the bridge, or the tunnel, they are on, nought off one.
        found = np.zeros(len(along))
        for begins, ends in self.built[kind]:
            for at in (along, along + self.stops[-1]):
                found = np.maximum(found, np.minimum(at - begins, ends - at))
        return found

    def run(self, node, many):
        # The places along a run of its stretches, its two ends among them (Roads::Along): by x and z, which way it
        # goes there, and its height, width and bank.
        count = len(self.stops) - 1
        pieces = np.concatenate([np.flatnonzero(self.node == (node + index) % count) for index in range(many)])
        heading = self.heading[pieces]
        turning = heading[:-1] + heading[1:]
        turning /= np.linalg.norm(turning, axis=1)[:, None]
        last = pieces[-1:]
        ends = self.start[last] + heading[-1:] * self.length[last][:, None]
        values = self.at(self.node[pieces], self.along[pieces]), self.at(self.node[last], self.along[last] + self.length[last])
        return (np.concatenate((self.start[pieces], ends)), np.concatenate((heading[:1], turning, heading[-1:])),
                np.concatenate(values))

    def at(self, node, along):
        length = self.stops[node + 1] - self.stops[node]
        share = (along - self.stops[node]) / length
        left = share - 1.0
        share, left, length = share[:, None], left[:, None], length[:, None]
        first, last = self.values[node], self.values[node + 1]
        return first + (last - first) * eased(share) + (
            self.rates[node] * left + self.rates[node + 1] * share) * (length * share * left)

    def climbs(self):
        # The steepest between each node and the next, in degrees.
        rise = self.at(self.node, self.along + self.length)[:, 0] - self.at(self.node, self.along)[:, 0]
        steep = np.degrees(np.arctan(np.abs(rise) / self.length))
        return [steep[self.node == node].max() for node in range(len(self.stops) - 1)]


class Over:
    # What a road is at the points of a grid it reaches (Roads::At), by their places in it, row after row: how far
    # from its middle and to the right of that, how far along, how wide, its height, and how much of the ground
    # there is its own.
    def __init__(self, way, along_x, along_z, spacing):
        reach = way.values[:, 1].max() / 2.0 + VERGE * spacing + way.values[:, 3].max()
        nearest = np.full((len(along_z), len(along_x)), np.inf)
        which = np.full(nearest.shape, -1, np.int32)
        ends = way.start + way.heading * way.length[:, None]
        low, high = np.minimum(way.start, ends) - reach, np.maximum(way.start, ends) + reach
        lefts, rights = np.searchsorted(along_x, low[:, 0]), np.searchsorted(along_x, high[:, 0], 'right')
        tops, bottoms = np.searchsorted(along_z, low[:, 1]), np.searchsorted(along_z, high[:, 1], 'right')
        # Out on a bridge the ground is not the road's.
        out = np.minimum(way.on('bridge', way.along), way.on('bridge', way.along + way.length))
        is_near = out < VERGE * spacing + way.values[:, 3].max()
        for piece in np.flatnonzero((lefts < rights) & (tops < bottoms) & is_near):
            window = slice(tops[piece], bottoms[piece]), slice(lefts[piece], rights[piece])
            (start_x, start_z), (east, south) = way.start[piece], way.heading[piece]
            x, z = along_x[window[1]] - start_x, along_z[window[0]][:, None] - start_z
            ahead = np.clip(x * east + z * south, 0.0, way.length[piece])
            distance = np.hypot(x - east * ahead, z - south * ahead)
            closer = distance < nearest[window]
            nearest[window][closer] = distance[closer]
            which[window][closer] = piece

        points = np.flatnonzero(which >= 0)
        piece, self.distance = which.ravel()[points], nearest.ravel()[points]
        offset = np.stack((along_x[points % len(along_x)], along_z[points // len(along_x)]), -1) - way.start[piece]
        self.heading = way.heading[piece]
        ahead = (offset * self.heading).sum(1)
        along = way.along[piece] + np.clip(ahead, 0.0, way.length[piece])
        self.across = offset[:, 1] * self.heading[:, 0] - offset[:, 0] * self.heading[:, 1]
        height, self.width, bank, self.shoulder = way.at(way.node[piece], along).T
        # For the ground a road ends where a bridge begins.
        out = way.on('bridge', along)
        self.distance = np.where(out > 0.0, np.maximum(self.distance, self.width / 2.0 + out), self.distance)
        level = self.width / 2.0 + VERGE * spacing
        past = np.maximum(self.distance - level, 0.0)
        with np.errstate(divide='ignore', invalid='ignore'):
            self.share = np.where(past > 0.0, 1.0 - eased(np.minimum(past / self.shoulder, 1.0)), 1.0)
        self.height = height - np.tan(np.radians(bank)) * np.clip(self.across, -level, level)
        # Into a tunnel it goes on level, is cut away, and is the hill's own.
        within = way.on('tunnel', along)
        is_mouth = (within < MOUTH_LEVEL * spacing) & (
            self.distance <= self.width / 2.0 + TUNNEL_SIDE + MOUTH_CUT * spacing)
        self.share = np.where(within > 0.0, is_mouth, self.share)
        self.cut = within >= (MOUTH_LEVEL - MOUTH_CUT) * spacing
        # Past an end, from it.
        is_past = (piece == 0) & (ahead < 0.0) | (piece == len(way.length) - 1) & (ahead > way.length[piece])
        self.along = np.where(is_past & (not way.closed), way.along[piece] + ahead, along)
        self.left = np.minimum(self.along, way.stops[-1] - self.along) if not way.closed else np.full(len(along), np.inf)
        self.points = points
        keep = self.share > 0.0
        for name, values in vars(self).items():
            setattr(self, name, values[keep])

    @property
    def past(self):
        return self.distance - self.width / 2.0


@functools.lru_cache(maxsize=32)
def way_of(nodes):
    return Way(*nodes)


@functools.lru_cache(maxsize=32)
def over(nodes, along_x, along_z, spacing):
    # Kept, so that of several roads only the one that moves is worked out again.
    return Over(way_of(nodes), np.frombuffer(along_x), np.frombuffer(along_z), spacing)


def laid_over(roads, along_x, along_z, spacing):
    # What the roads make of the points of a grid, by the names of a mesh's attributes, each point's in turn: how
    # much of the ground there is the roads', at what height (Roads::Height), and whether it is cut away; how much of each material they lay
    # (RoadLaid, ShoulderLaid), let fall below nought so that a triangle has its edge where the cook has it; and
    # where each strip lies (Roads::Strip), across, along in repeats and what is left of it, and which way.
    count = len(along_x) * len(along_z)
    found = [(road, over(nodes_of(road), along_x.tobytes(), along_z.tobytes(), spacing)) for road in roads]
    share, heights, weights, cut = np.zeros((4, count))
    past = np.full((2, count), np.inf)
    attributes = {}
    for road, here in found:
        weight = here.share / (1.0 + here.distance ** 2)
        heights[here.points] += here.height * weight
        weights[here.points] += weight
        share[here.points] = np.maximum(share[here.points], here.share)
        cut[here.points] = np.maximum(cut[here.points], here.cut)
        # The nearest road's edge, and the next's.
        first, second = past[:, here.points]
        past[:, here.points] = np.minimum(first, here.past), np.minimum(np.maximum(first, here.past), second)
        with np.errstate(divide='ignore', invalid='ignore'):
            of_shoulder = np.where(here.past > 0.0, 1.0 - here.past / here.shoulder, 1.0)
        for kind, name, amount in (('road', road['material'], -here.past / (spacing / PAINT_TEXELS)),
                                   ('shoulder', road['shoulder'], of_shoulder)):
            if name:
                laid = attributes.setdefault(f'{kind} {name}', np.full(count, NOWHERE))
                laid[here.points] = np.maximum(laid[here.points], np.maximum(amount, NOWHERE))
    ahead = np.zeros((count, 3))
    for road, here in found:
        if road['strip']:
            # A ring's repeat is fitted to whole ones round it.
            length = way_of(nodes_of(road)).stops[-1]
            repeat = length / max(1.0, math.floor(length / road['repeat'] + 0.5)) if road['closed'] else road['repeat']
            strip = attributes.setdefault(f"strip {road['strip']}", np.tile((0.0, 0.0, -1.0), (count, 1)))
            ours = here.past == past[0, here.points]
            points = here.points[ours]
            left = np.minimum(np.minimum(here.left[ours], past[1, points]), STRIP_VERGE * spacing - here.past[ours])
            strip[points] = np.stack(
                (here.across[ours] / here.width[ours], here.along[ours] / repeat, np.clip(left, -1.0, 1.0)), -1)
            ahead[points, 0], ahead[points, 1] = here.heading[ours, 0], -here.heading[ours, 1]
    attributes['road'] = np.stack((share, heights / np.where(weights > 0.0, weights, 1.0), cut), -1)
    attributes['ahead'] = ahead
    return attributes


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

    def attribute(self, name):
        return self.add('ShaderNodeAttribute', attribute_name=name).outputs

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


def weights_of(nodes, terrain, masks, height, lean, roads):
    # Each material's share of a place, as the cook has it (TerrainPaint::Tile): the rules in the list's order over
    # the first material, then all the paint in the same order, then the roads' shoulders and the roads. Worked out from the last laid to the first, so that
    # each takes its part of what those over it leave. And how much the roads and their shoulders leave of a place.
    left = 1.0
    weights = [0.0] * len(terrain.materials)

    def lay(index, over):
        nonlocal left
        weights[index] = nodes.math('MULTIPLY_ADD', over, left, weights[index])
        left = nodes.math('MULTIPLY', left, nodes.math('SUBTRACT', 1.0, over))

    for kind in ('road', 'shoulder'):
        for index in reversed(range(len(terrain.materials))):
            if terrain.names[index] in roads[kind]:
                amount = nodes.attribute(f'{kind} {terrain.names[index]}')['Fac']
                lay(index, nodes.math('MULTIPLY', amount, 1.0, clamp=True))
    beside_roads = left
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
    return weights, beside_roads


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


def blend_group(terrain, layers, roads, strips):
    # BlendGround (assets/shaders/include/ground.glsl), a node for a line of it: a group from the masks to a surface,
    # one for the clusters there are. A layer is its Layer, its mean colour and two images, or None where it could not be read, which
    # is drawn as a flat colour of its own. The roads are what they lay (laid_by), and the strips the
    # same as a layer each, by name.
    group = bpy.data.node_groups.new(COLLECTION, 'ShaderNodeTree')
    for name in terrain.names:
        group.interface.new_socket(name, in_out='INPUT', socket_type='NodeSocketFloat')
    for name in ('Plants', 'Unpainted'):
        group.interface.new_socket(name, in_out='INPUT', socket_type='NodeSocketFloat')
    for name in ('Colour Over', 'Way Over'):
        group.interface.new_socket(name, in_out='INPUT', socket_type='NodeSocketVector')
        group.interface.new_socket(f'{name}, Cover', in_out='INPUT', socket_type='NodeSocketFloat')
    group.interface.new_socket('Surface', in_out='OUTPUT', socket_type='NodeSocketShader')
    nodes = Nodes(group)
    masks = nodes.add('NodeGroupInput').outputs
    geometry = nodes.add('ShaderNodeNewGeometry').outputs
    normal = geometry['Normal']
    east, north, height = nodes.split(geometry['Position'])
    facing = nodes.split(nodes.vector('ABSOLUTE', normal))
    lean = nodes.math('DEGREES', nodes.math('ARCCOSINE', nodes.split(normal)[2]))
    weights, beside_roads = weights_of(nodes, terrain, masks, height, lean, roads)
    shares = strongest(nodes, weights)
    # The maps laid over it, which leave the roads and their shoulders as they are.
    colour_over, way_over = ((nodes.scale(masks[name], beside_roads), nodes.math('MULTIPLY', masks[f'{name}, Cover'], beside_roads))
                             for name in ('Colour Over', 'Way Over'))
    way = nodes.vector('NORMALIZE', nodes.vector(
        'ADD', nodes.scale(normal, nodes.math('SUBTRACT', 1.0, way_over[1])), way_over[0]))

    def tinted(colour, mean):
        # LaidTint (ground_blend.glsl).
        laid, cover = colour_over
        tint = nodes.vector('MULTIPLY', laid, tuple(1.0 / max(each, 1.0e-3) for each in mean))
        tint = nodes.vector('MINIMUM', tint, nodes.combine(*[nodes.math('MULTIPLY', cover, MOST_LAID_TINT)] * 3))
        return nodes.vector('MULTIPLY', colour, nodes.vector(
            'ADD', tint, nodes.combine(*[nodes.math('SUBTRACT', 1.0, cover)] * 3)))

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
            drawn.append((tinted(nodes.combine(*tone), tone), 0.0, flat, flat))
            continue
        lay, mean, colour_image, surface_image = layer
        above = nodes.scale(from_above, 1.0 / lay.repeat)
        side = nodes.scale(from_side, 1.0 / lay.repeat)
        colour_above, colour_side = nodes.image(colour_image, above), nodes.image(colour_image, side)
        colour = tinted(nodes.vector(
            'MULTIPLY', nodes.mix_vectors(colour_above[0], colour_side[0], steep), lay.tint), mean)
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
    colour = sums[0]

    # The roads' strips over it (LayRoad).
    for name, (lay, _, colour_image, surface_image) in strips.items():
        across, along, left = nodes.split(nodes.attribute(f'strip {name}')['Vector'])
        at = nodes.combine(nodes.math('ADD', across, 0.5), along, 0.0)
        ahead = nodes.attribute('ahead')['Vector']
        ahead_east, ahead_north, _ = nodes.split(ahead)
        right = nodes.combine(ahead_north, nodes.math('MULTIPLY', ahead_east, -1.0), 0.0)
        texel = nodes.image(colour_image, at)
        cover = nodes.math('MULTIPLY_ADD', texel[1], 0.5 / CUT_BAND, 0.5 - lay.cut * 0.5 / CUT_BAND, clamp=True)
        smooth = nodes.math(
            'MULTIPLY', nodes.math('MULTIPLY', cover, cover), nodes.math('MULTIPLY_ADD', cover, -2.0, 3.0))
        inside = nodes.math('LESS_THAN', nodes.math('ABSOLUTE', across), 0.5)
        shows = nodes.math('MULTIPLY', nodes.math('MULTIPLY', smooth, inside), nodes.math(
            'MULTIPLY', left, 1.0 / END_FADE, clamp=True))
        surface = nodes.image(surface_image, at)[0]
        slope = slopes(surface, 1.0)
        along_road = nodes.vector(
            'ADD', nodes.scale(right, slope[0]), nodes.scale(ahead, slope[1]))
        colour = nodes.mix_vectors(colour, texel[0], shows)
        tilt = nodes.mix_vectors(tilt, along_road, shows)
        roughness = nodes.mix(roughness, nodes.split(surface)[2], shows)
    colour = tint_plants(nodes, colour, *masks[len(terrain.names):len(terrain.names) + 2])
    surface = nodes.add('ShaderNodeBsdfPrincipled', (
        # The game's ground mirrors no sky, which here would pale it.
        ('Base Color', colour), ('Roughness', roughness), ('Specular IOR Level', 0.0),
        ('Normal', nodes.vector('NORMALIZE', nodes.vector('ADD', way, tilt)))))
    nodes.add('NodeGroupOutput', ((0, surface.outputs[0]),))
    return group


def tint_plants(nodes, colour, paint, unpainted):
    # Over the ground's colour, where there is more of the kind of plant being painted than unpainted, and where less.
    more = nodes.math('DIVIDE', nodes.math('SUBTRACT', paint, unpainted), nodes.math('SUBTRACT', 1.0, unpainted), clamp=True)
    less = nodes.math(
        'DIVIDE', nodes.math('SUBTRACT', unpainted, paint), nodes.math('MAXIMUM', unpainted, LEAST_SHARE), clamp=True)
    for share, tint in ((more, MORE_PLANTS), (less, LESS_PLANTS)):
        colour = nodes.mix_vectors(colour, tint, nodes.math('MULTIPLY', share, MOST_TINT))
    return colour


def show_plants(name):
    # The paint of this kind of plant is what tints the ground, or none's.
    for each in bpy.data.collections[COLLECTION].objects:
        ground = each.jettison_ground
        ground.shown_plants = name
        item = ground.plants.get(name)
        nodes = each.data.materials[0].node_tree.nodes
        nodes[PLANTS].image = item.mask if item else None
        nodes['unpainted'].outputs[0].default_value = item.unpainted / 255 if item else 0.0


def is_hole(nodes, at, mask):
    # Whether a square is cut: a corner of it is where all four squares round that are marked (TerrainField::IsHole).
    # A hole's own corners are cut across in the game, and square here.
    texel = 1.0 / mask.size[0]
    marked = {(right, up): nodes.split(nodes.add('ShaderNodeTexImage', (
        (0, nodes.vector('ADD', at, (right * texel, up * texel, 0.0))),),
        image=mask, extension='EXTEND', interpolation='Closest').outputs[0])[0] for right in (-1, 0, 1) for up in (-1, 0, 1)}
    found = 0.0
    for right in (0, 1):
        for up in (0, 1):
            corner = 1.0
            for beside in ((right - 1, up - 1), (right, up - 1), (right - 1, up), (right, up)):
                corner = nodes.math('MINIMUM', corner, marked[beside])
            found = nodes.math('MAXIMUM', found, corner)
    return nodes.math('GREATER_THAN', found, 0.5)


def lay_masks(material, group, masks, ground, over):
    nodes = Nodes(material.node_tree)
    at = nodes.add('ShaderNodeUVMap', uv_map='UVMap').outputs[0]
    # A mask's red, which is what is saved.
    paint = [nodes.split(nodes.image(mask, at, 'EXTEND')[0])[0] for mask in masks]
    surface = nodes.add('ShaderNodeGroup', node_tree=group)
    # That of plants is an image of none until show_plants, which is black.
    plants = nodes.add('ShaderNodeTexImage', ((0, at),), name=PLANTS, extension='EXTEND')
    unpainted = nodes.add('ShaderNodeValue', name='unpainted')
    for index, value in enumerate([*paint, nodes.split(plants.outputs[0])[0], unpainted.outputs[0]]):
        material.node_tree.links.new(value, surface.inputs[index])
    # The maps over it: the colour painted here over what is under it, each times how much it covers, and the way it faces,
    # from about the byte 128.
    colour, cover = nodes.combine(0.0, 0.0, 0.0), 0.0
    for image in filter(None, (ground.under, ground.over.mask)):
        texel = nodes.image(image, at, 'EXTEND')
        share = nodes.math('MULTIPLY', texel[1], over['color'])
        colour = nodes.mix_vectors(colour, texel[0], share)
        cover = nodes.mix(cover, 1.0, share)
    values = {'Colour Over': colour, 'Colour Over, Cover': cover}
    if ground.way:
        texel = nodes.image(ground.way, at, 'EXTEND')
        way = nodes.vector('MULTIPLY_ADD', texel[0], (255 / 127,) * 3, (-128 / 127,) * 3)
        values |= {'Way Over': nodes.scale(way, over['normal']),
                   'Way Over, Cover': nodes.math('MULTIPLY', texel[1], over['normal'])}
    for name, value in values.items():
        if isinstance(value, bpy.types.NodeSocket):
            material.node_tree.links.new(value, surface.inputs[name])
    # A triangle with a corner in a tunnel's mouth is cut too, and has some of that corner's one all over it.
    in_mouth = nodes.math('GREATER_THAN', nodes.split(nodes.attribute('road')['Vector'])[2], 0.0)
    shown = nodes.add('ShaderNodeMixShader', (
        (0, nodes.math('MAXIMUM', is_hole(nodes, at, ground.holes.mask), in_mouth)), (1, surface.outputs[0]),
        (2, nodes.add('ShaderNodeBsdfTransparent').outputs[0])))
    nodes.add('ShaderNodeOutputMaterial', ((0, shown.outputs[0]),))


class GroundMaterial(bpy.types.PropertyGroup):
    mask: bpy.props.PointerProperty(type=bpy.types.Image)
    # Added here, and not in the terrain's file until it is saved.
    is_new: bpy.props.BoolProperty()


class GroundPlants(bpy.types.PropertyGroup):
    # The paint of a kind of plant, made as it is first painted, and what grey of it is no paint at all. Or the marks of
    # the holes, which are there from the start.
    mask: bpy.props.PointerProperty(type=bpy.types.Image)
    unpainted: bpy.props.IntProperty()


def split_tilt(point):
    # The whole turns of a point's tilt, which say what marks it has, and the bank left of it.
    turns = round(point.tilt / math.tau)
    return turns, point.tilt - turns * math.tau


def marks_and_banks(road, points):
    # What there is from each of a road's nodes to the next, by its name for a file, and how each is banked.
    known = json.loads(road.marks or '[{}]')
    found = []
    for point in points:
        turns, bank = split_tilt(point)
        index = 2 * turns - 1 if turns > 0 else -2 * turns
        if abs(bank) <= MOST_BANK + BANK_SLACK and index < len(known):
            found.append(({**MARKS, **known[index]}, bank))
        else:
            # One that Blender has put between two others, of no whole number of turns: it is as the one before.
            found.append(found[-1] if found else (MARKS, 0.0))
    return found


def mark(road, point, marks, bank):
    # Its list only grows, so that a point whose tilt is taken back by undo finds what it had.
    known = json.loads(road.marks or '[{}]')
    marks = {key: value for key, value in marks.items() if value}
    if marks not in known:
        known.append(marks)
        road.marks = json.dumps(known)
    index = known.index(marks)
    turns = (index + 1) // 2 if index % 2 else -(index // 2)
    if abs(turns) > MOST_TURNS:
        raise GroundError(f'{road.id_data.name}: it has been marked in too many ways. Save, and open the ground again')
    point.tilt = bank + turns * math.tau


def points_of(obj):
    return [point for spline in obj.data.splines for point in spline.bezier_points]


def selected(points):
    return [index for index, point in enumerate(points) if point.select_control_point]


def read_bank(road):
    points = points_of(road.id_data)
    return math.degrees(marks_and_banks(road, points)[(selected(points) or [0])[0]][1]) if points else 0.0


def write_bank(road, value):
    points = points_of(road.id_data)
    known = marks_and_banks(road, points)
    for index in selected(points) or range(len(points[:1])):
        mark(road, points[index], known[index][0], min(max(math.radians(value), -MOST_BANK), MOST_BANK))


def has_mark(marks, key, name):
    return marks[key] == name if key in ONE else name in marks[key]


def selected_stretches(obj):
    # The nodes whose next one is selected with them.
    points = points_of(obj)
    chosen = set(selected(points))
    last = len(points) - (not obj.jettison_road.closed)
    return [index for index in sorted(chosen) if index < last and (index + 1) % len(points) in chosen]


def of_nodes(name, text, field, scale, least, most, **settings):
    # A value of a road's nodes, which Blender keeps with each point of a curve: the first selected one's, or its
    # first's, and set to every selected one.
    def points(road):
        found = points_of(road.id_data)
        return [found[index] for index in selected(found) or range(len(found[:1]))]

    def read(road):
        return next((getattr(point, field) * scale for point in points(road)), 0.0)

    def write(road, value):
        for point in points(road):
            setattr(point, field, min(max(value, least), most) / scale)

    return bpy.props.FloatProperty(
        name=name, description=text, get=read, set=write, soft_min=least, soft_max=most, precision=2, **settings)


def lay_again(self, _):
    # Which materials the roads are laid of has changed, and with it what the ground is drawn by. One not yet among
    # the roads is still being made.
    obj = ground_object()
    if obj and self.id_data in road_objects():
        ground = obj.jettison_ground
        terrain, _ = terrain_of(ground)
        for name in (self.material, self.shoulder):
            if name and name not in ground.materials:
                add_mask(ground, terrain, name).is_new = True
        show_materials(obj, terrain_of(ground)[0])
        show_roads()


def is_closed(road):
    return any(spline.use_cyclic_u for spline in road.id_data.data.splines)


def close(road, closed):
    # As Alt C does.
    for spline in road.id_data.data.splines:
        spline.use_cyclic_u = closed


class Road(bpy.types.PropertyGroup):
    # On a road's curve. Its file's name is this one's.
    marks: bpy.props.StringProperty()
    closed: bpy.props.BoolProperty(
        name='Ring', description='The road goes on from its last node to its first (Alt C does the same)',
        get=is_closed, set=close)
    file: bpy.props.StringProperty(name='Name', description='What its file is called: small letters, digits and -')
    material: bpy.props.StringProperty(
        name='Material', description='What the road is laid of, across its width', update=lay_again)
    shoulder: bpy.props.StringProperty(
        name='Shoulder', description='What lies beside it, thinning out to where the ground is its own',
        update=lay_again)
    strip: bpy.props.StringProperty(
        name='Lines', description='The material with its lines and ruts, laid along it. Empty for none', update=lay_again)
    repeat: bpy.props.FloatProperty(
        name='Repeat', description='The metres of road a repeat of the lines covers', min=1.0, default=ROAD['repeat'])
    steepest: bpy.props.FloatProperty(
        name='Steepest', description='The degrees it may climb, past which it is said here and by the cook',
        min=0.0, max=45.0, default=ROAD['steepest'])
    most_bank: bpy.props.FloatProperty(
        name='Most Bank', description='The degrees it may be banked, past which it is said here and by the cook',
        min=0.0, max=45.0, default=ROAD['mostBank'])
    width: of_nodes('Width', 'How wide the road is at the selected nodes, in metres', 'radius', 2.0, 0.5, 100.0)
    bank: bpy.props.FloatProperty(
        name='Bank', get=read_bank, set=write_bank, soft_min=-45.0, soft_max=45.0, precision=2,
        description='How it leans at the selected nodes, in degrees: above nought down to the right, as the road goes')
    slope: of_nodes(
        'Shoulder', 'How far from its edge the ground is its own again at the selected nodes, in metres',
        'weight_softbody', 1.0, LEAST_SHOULDER, 100.0)


class Ground(bpy.types.PropertyGroup):
    # On the cluster's object, so that undo and a .blend file keep it with its paint. A material's name is its item's.
    path: bpy.props.StringProperty()
    row: bpy.props.IntProperty()
    column: bpy.props.IntProperty()
    materials: bpy.props.CollectionProperty(type=GroundMaterial)
    plants: bpy.props.CollectionProperty(type=GroundPlants)
    holes: bpy.props.PointerProperty(type=GroundPlants)
    # The colour laid over it that the brush is for, if there is any, what else of colour lies under that, and which way
    # the ground faces by its normal maps. And the brush's colour while it paints something else.
    over: bpy.props.PointerProperty(type=GroundPlants)
    under: bpy.props.PointerProperty(type=bpy.types.Image)
    way: bpy.props.PointerProperty(type=bpy.types.Image)
    colour: bpy.props.FloatVectorProperty(default=DRY)
    # The kind of plant whose paint tints the ground.
    shown_plants: bpy.props.StringProperty()
    # The terrain's shape, the materials as they were laid, and the digests of the files as they were read, in JSON.
    shape: bpy.props.StringProperty()
    laid: bpy.props.StringProperty()
    digests: bpy.props.StringProperty()
    unread: bpy.props.StringProperty()
    unread_maps: bpy.props.StringProperty()
    # What the roads lay, as the ground was last drawn by, in JSON, and what is wrong with them.
    roads_lay: bpy.props.StringProperty()
    roads_wrong: bpy.props.StringProperty()


def masks_of(ground):
    return [*ground.materials, *ground.plants, ground.holes, ground.over]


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


def new_image(name, texels, space, **settings):
    side = len(texels)
    image = bpy.data.images.new(name, side, side, **settings)
    image.colorspace_settings.name = space
    pixels = np.ones((side, side, 4), np.float32)
    pixels[..., :texels.shape[2]] = texels[::-1] / np.float32(255)
    image.pixels.foreach_set(pixels.ravel())
    # Into the .blend file, which would otherwise save it black.
    image.pack()
    return image


def new_mask(name, paint):
    return new_image(name, paint[..., None].repeat(3, -1), 'Non-Color', alpha=False)


def texels_of(image):
    pixels = np.empty(len(image.pixels), np.float32)
    image.pixels.foreach_get(pixels)
    return np.round(pixels.reshape(image.size[1], image.size[0], 4)[::-1] * 255).astype(np.uint8)


def paint_of(image):
    return texels_of(image)[..., 0]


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


def road_objects():
    collection = bpy.data.collections.get(ROADS)
    return sorted((obj for obj in collection.objects if obj.type == 'CURVE'), key=lambda obj: obj.name) if collection else []


def new_road(road, file):
    # A curve for a road, its nodes' width, bank and shoulder kept as its points' radius, tilt and goal weight, which
    # Blender's own tools change and go between. A node whose handles are None has them where Blender puts them.
    curve = bpy.data.curves.new(f'road {file}', 'CURVE')
    curve.dimensions = '3D'
    curve.twist_mode = 'Z_UP'
    spline = curve.splines.new('BEZIER')
    spline.bezier_points.add(len(road['nodes']) - 1)
    spline.use_cyclic_u = road['closed']
    points = spline.bezier_points
    for point, node in zip(points, road['nodes']):
        x, y, z = node['place']
        point.co = (x, -z, y)
        point.radius = node['width'] / 2.0
        point.weight_softbody = max(node['shoulder'], LEAST_SHOULDER)
    for point in points:
        point.handle_left_type = point.handle_right_type = 'AUTO'
    # A handle that is not where Blender would have it was put there, and stays. Those past the road's ends are of
    # no matter.
    wanted = [(point, side, point.co + Vector((handle[0], -handle[1], 0.0)))
              for point, node in zip(points, road['nodes'])
              for side, handle in (('left', node['in']), ('right', node['out'])) if handle is not None]
    wanted = wanted if road['closed'] else wanted[1:-1]
    placed = [each for each in wanted if (getattr(each[0], f'handle_{each[1]}') - each[2]).xy.length > HANDLE_SLACK]
    for point, side, place in placed:
        for each in ('left', 'right'):
            setattr(point, f'handle_{each}_type', 'FREE')
        setattr(point, f'handle_{side}', place)
    obj = bpy.data.objects.new(curve.name, curve)
    obj.lock_rotation = obj.lock_scale = (True, True, True)
    # Seen through the ground it is cut into.
    obj.show_in_front = True
    data = obj.jettison_road
    data.file, data.material, data.shoulder, data.strip = file, road['material'], road['shoulder'], road['strip']
    data.repeat, data.steepest, data.most_bank = road['repeat'], road['steepest'], road['mostBank']
    for point, node in zip(points, road['nodes']):
        mark(data, point, {key: node[key] for key in MARKS}, math.radians(node['bank']))
    bpy.data.collections[ROADS].objects.link(obj)
    return obj


def road_of(obj):
    # A road as its file has it, from its curve.
    data, splines = obj.jettison_road, obj.data.splines
    if len(splines) != 1 or splines[0].type != 'BEZIER' or len(splines[0].bezier_points) < 2:
        raise GroundError(f'{obj.name}: a road is one Bezier curve of two nodes at least, and it is '
                          f'{len(splines)} of them. Make another road of the rest, or undo that')
    closed = splines[0].use_cyclic_u
    nodes = []
    for point, (marks, bank) in zip(splines[0].bezier_points, marks_and_banks(data, splines[0].bezier_points)):
        place, *handles = (obj.matrix_world @ each for each in (point.co, point.handle_left, point.handle_right))
        nodes.append({
            'place': [place.x, place.z, -place.y],
            **{key: [handle.x - place.x, place.y - handle.y] for key, handle in zip(('in', 'out'), handles)},
            'width': point.radius * 2.0, 'bank': math.degrees(bank),
            'shoulder': point.weight_softbody if point.weight_softbody > LEAST_SHOULDER else 0.0, **marks})
    # What lies past its ends is of no road.
    if not closed:
        nodes[0]['in'] = nodes[-1]['out'] = [0.0, 0.0]
        nodes[-1].update(MARKS)
    # To the millimetre its file keeps, so that what is shown is what will be cooked.
    for node in nodes:
        for key in NODE.keys() - MARKS.keys() | {'place'}:
            value = node[key]
            node[key] = [round(each, 3) for each in value] if isinstance(value, list) else round(value, 3)
    return {'material': data.material, 'shoulder': data.shoulder, 'strip': data.strip, 'repeat': data.repeat,
            'steepest': data.steepest, 'mostBank': data.most_bank, 'closed': closed, 'nodes': nodes}


def names_in(road, key):
    return {name for node in road['nodes'] for name in ([node[key]] if key in ONE else node[key]) if name}


def root_of(ground):
    return os.path.dirname(os.path.dirname(ground.path))


def roads_there(problems, root):
    roads = []
    for obj in road_objects():
        try:
            road = road_of(obj)
            way = way_of(nodes_of(road))
            roads.append(road)
        except GroundError as error:
            problems.append(str(error))
            continue
        for key in MARKS:
            for name in sorted(names_in(road, key)):
                path = kind_file(root, key, name)
                try:
                    read_yaml(path)
                except OSError:
                    problems.append(f'{obj.name}: there is no {os.path.relpath(path, root)}')
                except GroundError as error:
                    problems.append(str(error))
        for index, climb in enumerate(way.climbs(), 1):
            if climb > road['steepest']:
                problems.append(f'{obj.name}: {climb:.1f} degrees between nodes {index} and '
                                f'{index % len(road["nodes"]) + 1}')
        for index, node in enumerate(road['nodes'], 1):
            if abs(node['bank']) > road['mostBank']:
                problems.append(f"{obj.name}: node {index} is banked {abs(node['bank']):g} degrees")
    return roads


def laid_by(roads):
    return {kind: sorted({road[key] for road in roads} - {''})
            for kind, key in (('road', 'material'), ('shoulder', 'shoulder'), ('strip', 'strip'))}


def road_modifier(obj):
    # Raises or cuts the ground that is drawn and leaves the mesh, which is sculpted and saved, as it is.
    if modifier := obj.modifiers.get(ROADS):
        return modifier
    group = bpy.data.node_groups.get(ROADS)
    if group is None:
        group = bpy.data.node_groups.new(ROADS, 'GeometryNodeTree')
        for way in ('INPUT', 'OUTPUT'):
            group.interface.new_socket('Geometry', in_out=way, socket_type='NodeSocketGeometry')
        nodes = Nodes(group)
        x, y, own = nodes.split(nodes.add('GeometryNodeInputPosition').outputs[0])
        road = nodes.add('GeometryNodeInputNamedAttribute', (('Name', 'road'),), data_type='FLOAT_VECTOR').outputs[0]
        share, height, _ = nodes.split(road)
        moved = nodes.add('GeometryNodeSetPosition', (
            ('Geometry', nodes.add('NodeGroupInput').outputs[0]),
            ('Position', nodes.combine(x, y, nodes.mix(own, height, share)))))
        nodes.add('NodeGroupOutput', ((0, moved.outputs[0]),))
    modifier = obj.modifiers.new(ROADS, 'NODES')
    modifier.node_group = group
    return modifier


def heights_shown(spacing, squares):
    # The ground's own height, without its roads, by places' x and z in the game: of the clusters that are shown, as they
    # are shown, and nan elsewhere.
    grids = {}
    for each in bpy.data.collections[COLLECTION].objects:
        points = np.empty(len(each.data.vertices) * 3, np.float32)
        each.data.vertices.foreach_get('co', points)
        side = math.isqrt(len(each.data.vertices))
        grid = points.reshape(-1, 3)[:side * side].reshape(side, side, 3)
        grids[each.jettison_ground.row, each.jettison_ground.column] = grid[0, :, 0].copy(), grid[..., 2]
    size = squares * spacing

    def heights(x, z):
        found = np.full(len(x), np.nan)
        for (row, column), (lines, grid) in grids.items():
            here = np.flatnonzero((np.floor(z / size) == row) & (np.floor(x / size) == column))
            across, down = x[here] - column * size, z[here] - row * size
            left, top = (np.clip(np.searchsorted(lines, at, 'right') - 1, 0, len(lines) - 2) for at in (across, down))
            right = (across - lines[left]) / (lines[left + 1] - lines[left])
            lower = (down - lines[top]) / (lines[top + 1] - lines[top])
            north, south = (grid[each, left] * (1.0 - right) + grid[each, left + 1] * right for each in (top, top + 1))
            found[here] = north * (1.0 - lower) + south * lower
        return found
    return heights


def line_over(points):
    # The line over all the points that has no hollow in it, from the left (LineOver, Roadside.cpp).
    line = []
    for x, y in sorted(points):
        while line and (line[-1][0] == x or len(line) > 1 and (
                (line[-1][0] - line[-2][0]) * (y - line[-1][1]) - (line[-1][1] - line[-2][1]) * (x - line[-1][0])
                > -STRAIGHT)):
            line.pop()
        line.append((x, y))
    return np.array(line)


def built_along(road, root, spacing, ground):
    # A road's bridges and tunnels, and stakes and lines for what stands beside it, about where the cook has them (Roadside.cpp):
    # their points, and the edges and faces between those.
    points, edges, faces = [], [], []
    way = way_of(nodes_of(road))

    def kinds_in(key):
        for name in sorted(names_in(road, key)):
            try:
                yield name, read_yaml(kind_file(root, key, name))
            except (GroundError, OSError):
                # Said among what is wrong with the roads.
                continue

    def beside(run, side, corners):
        # The points so far out from the road's edge, on the right or the left, and over its surface there, a row of
        # them for each place along a run.
        places, heading, values = way.run(*run)
        height, width, bank, _ = values.T[..., None]
        out, up = np.array(corners, np.float64).T
        aside = side * (width / 2.0 + out)
        level = width / 2.0 + VERGE * spacing
        height = height - np.tan(np.radians(bank)) * np.clip(aside, -level, level) + up
        return np.stack((places[:, :1] - heading[:, 1:] * aside, -places[:, 1:] - heading[:, :1] * aside, height), -1)

    def wall(run, end, outline, parapet, lining):
        # Round a tunnel's mouth, its top along the ground there (LiningOf, Roadside.cpp), and open at its back where
        # the lining has got to by there.
        places, heading, values = way.run(*run)
        place, (height, width, bank, _) = places[end], values[end]
        ahead = heading[end] * (-1.0 if end else 1.0)
        half, depth = width / 2.0, (MOUTH_LEVEL + MOUTH_CUT) * spacing
        cut = half + TUNNEL_SIDE + MOUTH_CUT * spacing
        aside = cut + MOUTH_CUT * spacing
        far, across = (each.ravel() for each in np.meshgrid(
            np.linspace(0.0, depth, LOOKS), np.linspace(-aside, aside, 2 * LOOKS - 1), indexing='ij'))
        own = ground(place[0] + ahead[0] * far - heading[end, 1] * across,
                     place[1] + ahead[1] * far + heading[end, 0] * across)
        own = own - height + np.tan(np.radians(bank)) * across
        there = np.isfinite(own) & ((far >= MOUTH_LEVEL * spacing) | (np.abs(across) >= cut))
        far, across, own = far[there], across[there], own[there]
        room = [(-aside, 0.0), (aside, 0.0), *((side * (half + out), up) for out, up in outline for side in (-1.0, 1.0))]
        is_face = far * 3.0 <= depth
        lines = [line_over([*room, *zip(across[own_part].tolist(), own[own_part].tolist())])
                 for own_part in (is_face, ~is_face)]
        along = np.unique(np.concatenate([line[:, 0] for line in lines]))
        lift = parapet + max(0.0, (own - sum(share * np.interp(across, *line.T) for share, line in zip(
            (1.0 - far / depth, far / depth), lines))).max(initial=0.0))
        foot = min(0.0, own.min(initial=0.0)) - MOUTH_FOOT
        right = [(half + out, up) for out, up in outline]
        first, into = len(points), np.array((ahead[0], -ahead[1], 0.0)) * depth
        for line, back in zip(lines, (0.0, into)):
            face = np.array([*right, *((-out, up) for out, up in right[::-1]), (-half, foot), (-aside, foot),
                             *zip(along, np.interp(along, *line.T) + lift), (aside, foot), (half, foot)])
            points.extend((beside(run, 1.0, face - (half, 0.0))[end] + back).tolist())
        count, step = len(face), -1 if end else 1
        gone = np.concatenate(([0.0], np.cumsum(np.linalg.norm(np.diff(places[::step], axis=0), axis=1))))
        middle = max(up for _, up in outline) / 2.0
        for corner in range(2 * len(right)):
            side, up = (1.0, right[corner][1]) if corner < len(right) else (-1.0, right[2 * len(right) - 1 - corner][1])
            points[corner - count] = [np.interp(depth, gone, lining[::step, corner, axis]) + clear for axis, clear in enumerate((
                -heading[end, 1] * side * MOUTH_GAP, -heading[end, 0] * side * MOUTH_GAP, math.copysign(MOUTH_GAP, up - middle)))]
        faces.extend(([*range(first, first + count)], [*range(first + 2 * count - 1, first + count - 1, -1)]))
        # Its top and its two sides.
        faces.extend([index, index + 1, index + count + 1, index + count] for index in range(
            first + 2 * len(right) + 1, first + count - 2))

    for key, name, kind in ((key, *found) for key in ONE for found in kinds_in(key)):
        corners = [(0.0, 0.0), *((corner['out'], corner['up']) for corner in kind.get('outline', []))]
        for run in runs_of(road, lambda node: node[key] == name):
            rows = np.concatenate((beside(run, 1.0, corners), beside(run, -1.0, corners)[:, ::-1]), 1)
            index = len(points) + np.arange(rows.shape[0] * rows.shape[1]).reshape(rows.shape[:2])
            around = np.roll(index, -1, 1)
            faces += np.stack((index[:-1], index[1:], around[1:], around[:-1]), -1).reshape(-1, 4).tolist()
            if key == 'tunnel':
                rows += (0.0, 0.0, DECK_LIFT)
            points += rows.reshape(-1, 3).tolist()
            if key != 'tunnel':
                continue
            for end in (0, -1):
                wall(run, end, corners, kind.get('parapet', 0.6), rows)
    for key, side in (('right', 1.0), ('left', -1.0)):
        for name, kind in kinds_in(key):
            for run in runs_of(road, lambda node: name in node[key] and not any(node[one] for one in ONE)):
                line = beside(run, side, [(kind.get('out', 1.0), 0.0)])[:, 0]
                along = np.concatenate(([0.0], np.cumsum(np.linalg.norm(np.diff(line[:, :2], axis=0), axis=1))))
                count = max(1, math.floor(along[-1] / kind.get('every', 10.0) + 0.5))
                is_joined = kind.get('joined', False)
                at = np.arange(count + 1) if is_joined else np.arange(count) + 0.5
                foot = np.stack([np.interp(at * along[-1] / count, along, line[:, axis]) for axis in range(3)], -1)
                first = len(points)
                if is_joined:
                    points += (foot + (0.0, 0.0, KERB)).tolist()
                    edges += [(first + index, first + index + 1) for index in range(count)]
                else:
                    points += np.concatenate((foot, foot + (0.0, 0.0, STAKE))).tolist()
                    edges += [(first + index, first + index + count) for index in range(count)]
    return points, edges, faces


def show_built(roads, root, spacing, squares):
    # In one mesh for all the roads, which cannot be picked.
    obj = next((each for each in bpy.data.collections[ROADS].objects if each.type == 'MESH'), None)
    if obj is None:
        return
    points, edges, faces = [], [], []
    ground = heights_shown(spacing, squares)
    for road in roads:
        first = len(points)
        more = built_along(road, root, spacing, ground)
        points += more[0]
        edges += [[first + index for index in edge] for edge in more[1]]
        faces += [[first + index for index in face] for face in more[2]]
    obj.data.clear_geometry()
    obj.data.from_pydata(points, edges, faces)
    obj.data.update()


# The roads and the clusters as they were last shown, so that they are worked out only when a road has changed.
last_shown = None


def show_roads():
    # The roads on the ground that is drawn, as they now are.
    global last_shown
    obj = ground_object()
    if obj is None or obj.mode == 'EDIT':
        return
    problems = []
    roads = roads_there(problems, root_of(obj.jettison_ground))
    key = obj.name, obj.jettison_ground.path, json.dumps(roads), problems
    if key == last_shown:
        return
    last_shown = key
    ground = obj.jettison_ground
    if ground.roads_wrong != (wrong := '\n'.join(problems)):
        ground.roads_wrong = wrong
    _, _, spacing, _, squares = json.loads(ground.shape)
    squares = int(squares)
    for each in bpy.data.collections[COLLECTION].objects:
        mesh = each.data
        if not roads and ROADS not in each.modifiers:
            continue
        lines = np.arange(squares + 1) if each == obj else neighbour_lines(squares)
        if len(mesh.vertices) != len(lines) ** 2:
            continue
        road_modifier(each)
        place = each.jettison_ground
        attributes = laid_over(
            roads, (place.column * squares + lines) * spacing, (place.row * squares + lines) * spacing, spacing)
        gone = [name for name in mesh.attributes.keys()
                if name.startswith(('road ', 'shoulder ', 'strip ')) and name not in attributes]
        for name in gone:
            mesh.attributes.remove(mesh.attributes[name])
        for name, values in attributes.items():
            kind, field = ('FLOAT', 'value') if values.ndim == 1 else ('FLOAT_VECTOR', 'vector')
            attribute = mesh.attributes.get(name) or mesh.attributes.new(name, kind, 'POINT')
            attribute.data.foreach_set(field, values.astype(np.float32).ravel())
        mesh.update_tag()
    show_built(roads, root_of(ground), spacing, squares)
    if ground.roads_lay != json.dumps(laid_by(roads)):
        show_materials(obj, terrain_of(ground)[0])


@persistent
def follow_roads(*_):
    # Whatever Blender has changed: a node dragged, a road taken away, a step undone.
    if bpy.data.collections.get(ROADS):
        try:
            show_roads()
        except (GroundError, OSError) as error:
            print(f'Jettison ground: {error}')


@persistent
def show_again(*_):
    # What was shown may be gone with a step undone, or another file.
    global last_shown
    last_shown = None
    follow_roads()


def own_height(obj, x, y):
    # The ground's own height at a place, without its roads: as it is sculpted where it is open, and by its file
    # elsewhere. None where there is no ground.
    ground = obj.jettison_ground
    terrain = Terrain(ground.path)
    size = terrain.squares * terrain.spacing
    place = math.floor(-y / size), math.floor(x / size)
    column, row = x / terrain.spacing - place[1] * terrain.squares, -y / terrain.spacing - place[0] * terrain.squares
    left, top = min(int(column), terrain.squares - 1), min(int(row), terrain.squares - 1)
    if place == (ground.row, ground.column):
        if obj.mode == 'EDIT':
            obj.update_from_editmode()
        across = terrain.squares + 1
        corners = [[obj.data.vertices[(top + down) * across + left + right].co.z for right in (0, 1)] for down in (0, 1)]
    elif place in terrain.clusters():
        corners = terrain.metres(terrain.read_heights(place)[top:top + 2, left:left + 2]).tolist()
    else:
        return None
    right, down = column - left, row - top
    north, south = (first + right * (last - first) for first, last in corners)
    return north + down * (south - north)


def show_materials(obj, terrain):
    # The materials that draw a cluster and its neighbours, made again: which materials there are, or how they lie,
    # has changed. Returns what could not be read.
    # One map of the whole ground is over every cluster shown.
    read_map = functools.lru_cache(1)(read_image)
    grounds = [each.jettison_ground for each in bpy.data.collections[COLLECTION].objects]
    new = [ground for ground in grounds if ground.holes.mask is None]
    for what in ('color', 'normal'):
        for ground in new:
            try:
                read_maps(ground, terrain, what, read_map)
            except (GroundError, OSError) as error:
                ground.unread_maps += f'{error}\n'
    problems = sorted({each for ground in grounds for each in ground.unread_maps.splitlines()})
    for each in bpy.data.collections[COLLECTION].objects:
        ground = each.jettison_ground
        for name in terrain.names:
            if name not in ground.materials:
                add_mask(ground, terrain, name)
        if ground.holes.mask is None:
            ground.holes.name, ground.holes.mask = HOLES, read_mask(ground, terrain, HOLES)
    files = material_files(roots_of(terrain))
    ktx = bpy.path.abspath(preferences().ktx) or shutil.which('ktx')

    def read(name, is_strip=False):
        try:
            if name not in files:
                raise GroundError(f'no {name}{MATERIAL} in the content or the library')
            layer = Layer(*files[name])
            if 'baseColor' not in layer.maps or not (layer.can_be_laid or is_strip):
                raise GroundError('ground cannot be laid of it: it needs the program mesh, a colour and "ground"')
            return (layer, layer.mean(ktx), *layer.files(ktx))
        except (GroundError, OSError) as error:
            problems.append(f'{name}: {error}')
        return None

    roads = laid_by(roads_there([], root_of(ground)))
    with ThreadPoolExecutor() as pool:
        found = [*pool.map(read, terrain.names), *pool.map(functools.partial(read, is_strip=True), roads['strip'])]
    layers = []
    for layer in found:
        if layer is not None:
            images = [bpy.data.images.load(path, check_existing=True) for path in layer[2:]]
            for image, space in zip(images, ('sRGB', 'Non-Color')):
                image.reload()
                image.colorspace_settings.name = space
                # Its alpha is a height, and its colour stands without it.
                image.alpha_mode = 'CHANNEL_PACKED'
            layer = (*layer[:2], *images)
        layers.append(layer)
    last = bpy.data.node_groups.get(COLLECTION)
    strips = {name: layer for name, layer in zip(roads['strip'], layers[len(terrain.names):]) if layer}
    group = blend_group(terrain, layers[:len(terrain.names)], roads, strips)
    for each in bpy.data.collections[COLLECTION].objects:
        lay_cluster(each, terrain, group)
    show_plants(obj.jettison_ground.shown_plants)
    if last:
        bpy.data.node_groups.remove(last)
        group.name = COLLECTION
    ground = obj.jettison_ground
    ground.laid = json.dumps(terrain.materials)
    ground.roads_lay = json.dumps(roads)
    ground.unread = '\n'.join(problems)
    return problems


def lay_cluster(obj, terrain, group):
    ground = obj.jettison_ground
    masks = {item.name: item.mask for item in ground.materials}
    lay_masks(obj.data.materials[0], group, [masks[name] for name in terrain.names], ground, terrain.over)


def read_maps(ground, terrain, what, read):
    place = (ground.row, ground.column)
    is_open = bool(ground.path)
    most = MOST_SHOWN if is_open else MOST_BESIDE
    maps = terrain.maps_on(place, what)
    if what == 'normal':
        texels = picture_of(terrain, {path: each for reach in maps for path, each in reach.items()}, what, most, read)
        if texels is not None:
            ground.way = new_image(f'way over {name_of(place)}', texels, 'Non-Color', alpha=True)
            # What it says is times how much it covers already.
            ground.way.alpha_mode = 'CHANNEL_PACKED'
        return
    painted = terrain.painted_maps(place)
    if is_open:
        for path in painted:
            remember(ground, path)
    under = {path: each for reach in maps for path, each in reach.items() if path not in painted}
    if (texels := picture_of(terrain, under, what, most, read)) is not None:
        ground.under = new_image(f'colour under {name_of(place)}', texels, 'sRGB', alpha=True)
    texels = picture_of(terrain, painted, what, MOST_PAINTED if is_open else most, read)
    if texels is not None:
        set_over(ground, texels)


def set_over(ground, texels):
    ground.over.name = MAPS
    ground.over.mask = new_image(f'colour over {name_of((ground.row, ground.column))}', texels, 'sRGB', alpha=True)


def add_mask(ground, terrain, material):
    item = ground.materials.add()
    item.name = material
    item.mask = read_mask(ground, terrain, material)
    return item


def add_plants(ground, terrain, plant):
    unpainted = terrain.unpainted(plant)
    mask = read_mask(ground, terrain, f'{PLANTS}/{plant}', unpainted)
    item = ground.plants.add()
    item.name, item.mask, item.unpainted = plant, mask, unpainted


def read_mask(ground, terrain, paint, unpainted=0):
    place = (ground.row, ground.column)
    step = 1 if ground.path else neighbour_step(terrain.squares)
    mask = new_mask(
        f'{paint} {name_of(place)}', terrain.read_paint(paint, place, unpainted)[step // 2::step, step // 2::step])
    if ground.path:
        remember(ground, terrain.paint_file(paint, place))
    return mask


# The files as this add-on last read or wrote them, which undoing past a save does not take back as it does what is
# kept on the object.
last_known = {}


def remember(ground, path):
    # A file as it is, to see at a save whether anything else has written it.
    last_known[path] = digest(path)
    ground.digests = json.dumps({**json.loads(ground.digests or '{}'), path: last_known[path]})


def neighbour_step(squares):
    return max(1, squares // NEIGHBOUR_SQUARES)


def neighbour_lines(squares):
    # Those of a neighbour's samples that are shown, its last among them.
    return np.unique(np.append(np.arange(0, squares, neighbour_step(squares)), squares))


def close_cluster():
    # What was open here goes; no file is touched.
    global last_shown
    last_shown = None
    collection = bpy.data.collections.get(COLLECTION)
    if collection is None:
        return
    if bpy.context.mode != 'OBJECT':
        bpy.ops.object.mode_set(mode='OBJECT')
    gone = [collection]
    if roads := bpy.data.collections.get(ROADS):
        gone += [roads, *roads.objects, *(obj.data for obj in roads.objects)]
    if landforms := bpy.data.collections.get(LANDFORMS):
        meshes = {obj.data for obj in landforms.objects if obj.type == 'MESH'}
        gone += [landforms, *landforms.objects, *meshes, *{each for mesh in meshes for each in mesh.materials if each}]
    for obj in collection.objects:
        gone += [obj, obj.data, *obj.data.materials]
        ground = obj.jettison_ground
        gone += filter(None, (*(item.mask for item in masks_of(ground)), ground.under, ground.way))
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
        terrain.read_paint(HOLES, each)
    roads = {path: read_road(path) for path in terrain.road_files()}
    for path, road in roads.items():
        if unknown := {road['material'], road['shoulder']} - {'', *terrain.names}:
            raise GroundError(f'{path}: it is laid of {", ".join(unknown)}, which the terrain does not have')
    close_cluster()
    collection = bpy.data.collections.new(COLLECTION)
    bpy.context.scene.collection.children.link(collection)
    collection.children.link(bpy.data.collections.new(ROADS))
    built = bpy.data.objects.new(BUILT, bpy.data.meshes.new(BUILT))
    built.hide_select = True
    bpy.data.collections[ROADS].objects.link(built)
    for each in around:
        is_open = each == place
        lines = np.arange(terrain.squares + 1) if is_open else neighbour_lines(terrain.squares)
        obj = new_grid(f'ground {name_of(each)}', terrain, each, heights[each], lines)
        collection.objects.link(obj)
        obj.data.materials.append(bpy.data.materials.new(obj.name))
        ground = obj.jettison_ground
        ground.row, ground.column = each
        if is_open:
            ground.path = terrain.path
            ground.shape = json.dumps(terrain.shape)
            remember(ground, terrain.heights_file(place))
            for path, road in roads.items():
                remember(ground, path)
                new_road(road, os.path.basename(path)[:-len('.yaml')])
            opened = obj
        else:
            obj.hide_select = True
    unread = show_landforms(terrain, around)
    for obj in bpy.context.selected_objects:
        obj.select_set(False)
    opened.select_set(True)
    bpy.context.view_layer.objects.active = opened
    # The engine's tonemap, so that a colour is not far from the game's.
    bpy.context.scene.view_settings.view_transform = 'Khronos PBR Neutral'
    show_cluster(opened, terrain)
    problems = show_materials(opened, terrain)
    show_roads()
    return problems + unread


def show_landforms(terrain, around):
    # The models set into the ground there, where their files have them, to see: they cannot be picked. Returns what
    # could not be read.
    folder = os.path.join(terrain.root, 'defs', 'landforms', os.path.basename(terrain.folder))
    collection = bpy.data.collections.new(LANDFORMS)
    bpy.data.collections[COLLECTION].children.link(collection)
    size, problems = terrain.squares * terrain.spacing, []
    for name in sorted(os.listdir(folder)) if os.path.isdir(folder) else []:
        if not name.endswith('.yaml'):
            continue
        before = set(bpy.data.objects)
        try:
            landform = read_yaml(os.path.join(folder, name))
            x, y, z = landform['place']
            if (math.floor(z / size), math.floor(x / size)) not in around:
                continue
            bpy.ops.import_scene.gltf(filepath=os.path.join(terrain.root, landform['model']))
        except (GroundError, OSError, RuntimeError, KeyError, ValueError) as error:
            problems.append(f'{name}: {error}')
            continue
        stands = Matrix.Translation((x, -z, y)) @ Matrix.Rotation(math.radians(landform.get('turn', 0.0)), 4, 'Z')
        for obj in set(bpy.data.objects) - before:
            # What it collides by is not drawn.
            if obj.name.startswith('collision-'):
                bpy.data.objects.remove(obj)
                continue
            for other in obj.users_collection:
                other.objects.unlink(obj)
            collection.objects.link(obj)
            obj.hide_select = True
            if obj.parent is None:
                obj.matrix_world = stands @ obj.matrix_world
    return problems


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
    if any(modifier.name != ROADS for modifier in obj.modifiers) or mesh.shape_keys:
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
    more_plants = [item.name for item in ground.plants
                   if item.name not in terrain.plants and (paint_of(item.mask) != item.unpainted).any()]
    if added or more_plants:
        with open(terrain.path, encoding='utf-8', newline='') as file:
            text = file.read()
        text = with_materials(text, added) if added else text
        files[terrain.path] = with_plants(text, more_plants) if more_plants else text
    before = terrain.read_heights(place)
    samples = samples_of(obj, terrain, before, notes)
    if (samples != before).any():
        files[terrain.heights_file(place)] = samples
        # The samples on a join are in the files either side of it.
        for other in terrain.clusters():
            down, right = other[0] - place[0], other[1] - place[1]
            if other == place or abs(down) > 1 or abs(right) > 1:
                continue
            theirs = terrain.read_heights(other)
            shared = theirs[SHARED[-down], SHARED[-right]]
            if (shared != samples[SHARED[down], SHARED[right]]).any():
                shared[...] = samples[SHARED[down], SHARED[right]]
                files[terrain.heights_file(other)] = theirs
    painted = [(item, item.name, 0) for item in ground.materials if item.name in terrain.names]
    painted += [(item, f'{PLANTS}/{item.name}', item.unpainted) for item in ground.plants]
    painted.append((ground.holes, HOLES, 0))
    for item, name, unpainted in painted:
        was = terrain.read_paint(name, place, unpainted)
        if item.mask is None or tuple(item.mask.size) != was.shape:
            raise GroundError(f'the paint of {item.name} is gone or of another size. Undo what changed it')
        paint = paint_of(item.mask)
        if (paint != was).any():
            files[terrain.paint_file(name, place)] = paint if (paint != unpainted).any() else None
    return {**files, **changed_over(ground, terrain), **changed_roads(ground, terrain)}


def changed_over(ground, terrain):
    # The files of the colour over it, where that has been painted.
    if ground.over.mask is None:
        return {}
    maps = terrain.painted_maps((ground.row, ground.column))
    texels = texels_of(ground.over.mask)
    was = picture_of(terrain, maps, 'color', MOST_PAINTED)
    if was is None:
        was = np.zeros_like(texels)
    if was.shape != texels.shape:
        raise GroundError('the colour over the ground is gone or of another size. Undo what changed it')
    # What covers nothing is of no colour.
    is_other = (texels != was).any(-1) & ((texels[..., 3] > 0) | (was[..., 3] > 0))
    files = {}
    for path, (where, _) in maps.items():
        window = window_of(where, len(texels))
        if is_other[window].any():
            files[path] = texels[window] if texels[window][..., 3].any() else None
    return files


def changed_roads(ground, terrain):
    # Those that are not as their files have them, and None for one taken away that was opened here.
    files, known = {}, json.loads(ground.digests)
    for obj in road_objects():
        name = obj.jettison_road.file
        if not re.fullmatch(r'[a-z0-9]+(-[a-z0-9]+)*', name):
            raise GroundError(f'{obj.name}: its name is "{name}", and a file\'s is small letters, digits and hyphens')
        path = os.path.join(terrain.roads, f'{name}.yaml')
        if path in files:
            raise GroundError(f'two roads are named {name}: give one another name')
        if os.path.exists(path) and path not in known:
            raise GroundError(f'{path} is there already, and was not opened here: name the road otherwise')
        road = road_of(obj)
        way_of(nodes_of(road))
        if not road['material']:
            raise GroundError(f'{obj.name}: it has no material')
        files[path] = road_text(road)
    kept = {}
    for path, text in files.items():
        if not os.path.exists(path):
            kept[path] = text
        elif road_text(read_road(path)) != text:
            # What is said of it at its top stays.
            with open(path, encoding='utf-8') as file:
                kept[path] = re.match(r'(#.*\n)*', file.read())[0] + text
    gone = {path: None for path in known
            if os.path.dirname(path) == terrain.roads and path not in files and os.path.exists(path)}
    return {**kept, **gone}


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
    for path in {*json.loads(ground.digests), *(path for path in files if os.path.dirname(path) == terrain.roads)}:
        remember(ground, path)
    for item in masks_of(ground):
        if item.mask and item.mask.is_dirty:
            item.mask.pack()
    for each in bpy.data.collections[COLLECTION].objects:
        place = (each.jettison_ground.row, each.jettison_ground.column)
        if each == obj or terrain.heights_file(place) not in files:
            continue
        lines = neighbour_lines(terrain.squares)
        points = np.empty(len(lines) ** 2 * 3, np.float32)
        each.data.vertices.foreach_get('co', points)
        points[2::3] = terrain.metres(terrain.read_heights(place)[np.ix_(lines, lines)]).ravel()
        each.data.vertices.foreach_set('co', points)
        each.data.update()
    if json.dumps(terrain.materials) != ground.laid:
        show_materials(obj, terrain)
    if live := preferences().live:
        try:
            copy_live(terrain, bpy.path.abspath(live))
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


class GROUND_OT_import(GroundOperator, bpy.types.Operator, ImportHelper):
    bl_idname = 'ground.import_tiles'
    bl_label = 'Import Tiles'
    bl_description = ("Takes in the tiles another program has made, such as World Machine or Gaea: heights, a material's "
                      'paint, or a colour or a normal map to lie over the ground')

    filename_ext = ''
    filter_glob: bpy.props.StringProperty(default='*.png;*.tif;*.tiff;*.bmp;*.r16;*.raw', options={'HIDDEN'})
    terrain: bpy.props.StringProperty(
        name='Terrain', description=f'The {TERRAIN} file of the ground they are for, which has to be there')
    what: bpy.props.EnumProperty(name='They Are', items=(
        ('heights', 'Heights', "Grey, black the terrain file's lowest and white its highest"),
        ('paint', 'Paint', 'A mask of where one material lies, grey, white where it is whole'),
        ('color', 'Colour', 'A colour map to lie over the materials'),
        ('normal', 'Normals', 'A normal map of the whole ground, in place of its own')))
    material: bpy.props.StringProperty(name='Material', description='Which of its materials the paint is of')
    over: bpy.props.EnumProperty(name='Each Over', items=(
        ('tile', 'A Tile', "The terrain file's squares"),
        ('cluster', 'A Cluster', "The terrain file's squares by its tiles"),
        ('open', 'The Open Cluster', 'This one picture, over the cluster that is open, whatever its name')))
    grows_north: bpy.props.BoolProperty(
        name='Y Grows North', default=True, description='The tile of the greatest y is the northernmost, as in World Machine')
    discard: bpy.props.BoolProperty(
        name='Discard Changes', description='Take them in though the open ground has changes that are not saved',
        options={'SKIP_SAVE'})

    @classmethod
    def poll(cls, context):
        return True

    def invoke(self, context, event):
        if obj := ground_object():
            self.terrain = obj.jettison_ground.path
        return super().invoke(context, event)

    def draw(self, context):
        layout = self.layout
        for name in ('terrain', 'what', *(('material',) if self.what == 'paint' else ()), 'over', 'grows_north', 'discard'):
            layout.prop(self, name)

    def run(self, context):
        obj = ground_object()
        if obj and not self.discard and (unsaved := changed_files(obj, [])):
            raise GroundError(f'not saved: {short(unsaved)}. Save, or import with Discard Changes')
        terrain = Terrain(self.terrain)
        ground = obj.jettison_ground if obj else None
        is_open = ground is not None and os.path.realpath(ground.path) == terrain.path
        if self.over == 'open' and not is_open:
            raise GroundError(f'no cluster of {terrain.path} is open')
        export = Export(terrain, self.filepath, self.what in ('heights', 'paint'), self.over == 'tile', self.grows_north,
                        (ground.row, ground.column) if self.over == 'open' else None)
        files = {'heights': lambda: heights_from(terrain, export), 'paint': lambda: paint_from(terrain, export, self.material)
                 }.get(self.what, lambda: maps_from(terrain, export, self.what))()
        write_all(files)
        self.report({'INFO'}, f'Took in {len(export.places)} pictures, written as {len(files)} files')
        self.tell(export.notes)
        # The ground as it now is, where it was open, or where the first of them is.
        self.tell(open_cluster(Terrain(terrain.path), (ground.row, ground.column) if is_open else export.clusters[0]))
        if live := preferences().live:
            copy_live(terrain, bpy.path.abspath(live))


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
        show_plants('')
        paint_mask(context, item.mask, 1.0)


class GROUND_OT_paint_over(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.paint_over'
    bl_label = 'Colour'
    bl_description = "Paints the brush's colour over the materials, which keep their grain. The game shows it as far as the ground is seen"
    bl_options = {'REGISTER', 'UNDO'}

    is_back: bpy.props.BoolProperty(options={'SKIP_SAVE'})

    @classmethod
    def description(cls, context, properties):
        return 'Paints it away again' if properties.is_back else cls.bl_description

    def run(self, context):
        obj = ground_object()
        ground = obj.jettison_ground
        terrain, _ = terrain_of(ground)
        if ground.over.mask is None:
            # One that could not be read is not painted over.
            picture_of(terrain, terrain.painted_maps((ground.row, ground.column)), 'color', MOST_PAINTED)
            side = min(terrain.squares * COLOUR_TEXELS, MOST_PAINTED)
            set_over(ground, np.zeros((side, side, 4), np.uint8))
            lay_cluster(obj, terrain, bpy.data.node_groups[COLLECTION])
        show_plants('')
        paint_mask(context, ground.over.mask, None, 'ERASE_ALPHA' if self.is_back else 'MIX')


def paint_mask(context, mask, grey, blend='MIX'):
    # A mask is white where there is most of what it is of, whatever the brush was last used for. With no grey it is the
    # colour over the ground, which keeps the brush's own.
    ground = ground_object().jettison_ground
    context.view_layer.objects.active = ground_object()
    bpy.ops.object.mode_set(mode='TEXTURE_PAINT')
    paint = context.tool_settings.image_paint
    paint.mode = 'IMAGE'
    if ground.over.mask and paint.canvas == ground.over.mask:
        ground.colour = paint.unified_paint_settings.color
    paint.canvas = mask
    if paint.brush:
        paint.brush.blend = blend
    colour = ground.colour if grey is None else (grey, grey, grey)
    for colours in filter(None, (paint.brush, paint.unified_paint_settings)):
        colours.color = colour
        colours.secondary_color = colour if grey is None else (0.0, 0.0, 0.0)


class GROUND_OT_paint_plants(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.paint_plants'
    bl_label = 'Paint Plants'
    bl_description = 'Paints more of this kind of plant, shown green. Hold Ctrl for none, shown red where it would grow by itself'
    bl_options = {'REGISTER', 'UNDO'}

    plant: bpy.props.StringProperty()
    is_back: bpy.props.BoolProperty(options={'SKIP_SAVE'})

    @classmethod
    def description(cls, context, properties):
        return 'Paints it back to what grows there by itself' if properties.is_back else cls.bl_description

    def run(self, context):
        obj = ground_object()
        terrain, _ = terrain_of(obj.jettison_ground)
        if self.plant not in obj.jettison_ground.plants:
            for each in bpy.data.collections[COLLECTION].objects:
                add_plants(each.jettison_ground, terrain, self.plant)
        item = obj.jettison_ground.plants[self.plant]
        show_plants(self.plant)
        paint_mask(context, item.mask, item.unpainted / 255 if self.is_back else 1.0)


class GROUND_OT_paint_holes(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.paint_holes'
    bl_label = 'Holes'
    bl_description = 'Paints the ground away, by the square, for a cave or a cellar to be set there. Hold Ctrl to fill it in'

    def run(self, context):
        show_plants('')
        paint_mask(context, ground_object().jettison_ground.holes.mask, 1.0)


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
            for name, (path, roots) in sorted(material_files(roots_of(terrain)).items()):
                if name not in terrain.names and can_be_laid(path, roots, terrain):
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
def layer_of(path, roots, _):
    # Kept until the file changes: Blender asks for the list of them at every key typed in its search.
    return Layer(path, roots)


def can_be_laid(path, roots, terrain):
    try:
        layer = layer_of(path, roots, os.path.getmtime(path))
    except (GroundError, OSError):
        return False
    repeats = terrain.tile * terrain.spacing / layer.repeat if layer.can_be_laid else 0.0
    # The cook refuses a repeat that would break off at a tile's edge.
    return repeats >= 1.0 and abs(repeats - round(repeats)) < 1.0e-4


def edit_road(context, obj):
    if context.mode != 'OBJECT':
        bpy.ops.object.mode_set(mode='OBJECT')
    for each in context.selected_objects:
        each.select_set(False)
    obj.select_set(True)
    context.view_layer.objects.active = obj
    bpy.ops.object.mode_set(mode='EDIT')


class GROUND_OT_new_road(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.new_road'
    bl_label = 'New Road'
    bl_description = 'Lays a short road in the middle of the view, to be drawn on from its end with E'
    bl_options = {'REGISTER', 'UNDO'}

    def run(self, context):
        obj = ground_object()
        ground = obj.jettison_ground
        terrain, _ = terrain_of(ground)
        library = material_files(roots_of(terrain))
        road = {**ROAD, **{key: name if name in library else '' for key, name in NEW_ROAD.items()}}
        road['material'] = road['material'] or terrain.names[0]
        size = terrain.squares * terrain.spacing
        view = getattr(context.space_data, 'region_3d', None)
        middle = view.view_location if view else obj.location + Vector((size / 2.0, -size / 2.0, 0.0))
        # The whole of it on the cluster that is open.
        x = min(max(middle.x, obj.location.x + NEW_LENGTH / 2.0), obj.location.x + size - NEW_LENGTH / 2.0)
        y = min(max(middle.y, obj.location.y - size), obj.location.y)
        road['nodes'] = [{**NODE, 'in': None, 'out': None, 'place': [at, own_height(obj, at, y), -y]}
                         for at in (x - NEW_LENGTH / 2.0, x + NEW_LENGTH / 2.0)]
        names = {each.jettison_road.file for each in road_objects()}
        name = next(name for name in ('road', *(f'road-{number}' for number in range(2, len(names) + 3)))
                    if name not in names and not os.path.exists(os.path.join(terrain.roads, f'{name}.yaml')))
        curve = new_road(road, name)
        for each in curve.data.splines[0].bezier_points:
            each.select_control_point = each.select_left_handle = each.select_right_handle = False
        last = curve.data.splines[0].bezier_points[-1]
        last.select_control_point = last.select_left_handle = last.select_right_handle = True
        # Has its materials among the ground's, and the ground drawn with them.
        lay_again(curve.jettison_road, context)
        edit_road(context, curve)


class GROUND_OT_road(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.road'
    bl_label = 'Road'
    bl_description = 'Moves this road\'s nodes: click one, then G to drag it, or E at the end to go on'

    name: bpy.props.StringProperty()

    def run(self, context):
        obj = bpy.data.objects.get(self.name)
        if obj not in road_objects():
            raise GroundError(f'there is no road {self.name}')
        edit_road(context, obj)


class GROUND_OT_set_down(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.set_down'
    bl_label = 'Set on Ground'
    bl_description = 'Puts the selected nodes at the height the ground has there without the road'
    bl_options = {'REGISTER', 'UNDO'}

    @classmethod
    def poll(cls, context):
        return super().poll(context) and context.active_object in road_objects()

    def run(self, context):
        obj = context.active_object
        points = [point for spline in obj.data.splines for point in spline.bezier_points if point.select_control_point]
        if not points:
            raise GroundError('no node is selected')
        for point in points:
            place = obj.matrix_world @ point.co
            height = own_height(ground_object(), place.x, place.y)
            if height is None:
                raise GroundError('a node is past the edge of the ground')
            by = Vector((0.0, 0.0, height - place.z))
            left, right = point.handle_left + by, point.handle_right + by
            point.co += by
            point.handle_left, point.handle_right = left, right
        obj.data.update_tag()


class GROUND_OT_mark(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.mark'
    bl_label = 'Between Nodes'
    bl_description = 'Puts this between the selected nodes, or takes it away'
    bl_options = {'REGISTER', 'UNDO'}

    key: bpy.props.StringProperty()
    name: bpy.props.StringProperty()

    def run(self, context):
        obj = context.active_object
        if obj not in road_objects() or not (stretches := selected_stretches(obj)):
            raise GroundError('two nodes that follow each other have to be selected')
        if self.key not in MARKS or self.name not in kinds(root_of(ground_object().jettison_ground), self.key):
            raise GroundError(f'there is no {self.key} {self.name}')
        points = points_of(obj)
        known = marks_and_banks(obj.jettison_road, points)
        is_there = all(has_mark(known[index][0], self.key, self.name) for index in stretches)
        for index in stretches:
            marks, bank = known[index]
            if self.key in ONE:
                marks = {**marks, **dict.fromkeys(ONE, ''), self.key: '' if is_there else self.name}
            else:
                others = [name for name in marks[self.key] if name != self.name]
                marks = {**marks, self.key: others if is_there else sorted([*others, self.name])}
            mark(obj.jettison_road, points[index], marks, bank)
        obj.data.update_tag()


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


class GROUND_OT_show(GroundOperator, bpy.types.Operator):
    bl_idname = 'ground.show'
    bl_label = 'Show in Game'
    bl_description = 'Starts the game on the ground as it was last saved. Each save then shows there while it runs'

    def run(self, context):
        if running:
            stop_game()
            return
        obj = ground_object()
        preferences().live = show_in_game(Terrain(obj.jettison_ground.path))
        if unsaved := changed_files(obj, []):
            self.tell([f'not in the game until it is saved: {short(unsaved)}'])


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


def draw_plants(layout, ground, canvas):
    # Every kind there is; the terrain's file lists one from its first save with some painted.
    column = layout.column(align=True)
    column.label(text='Plants')
    for name in kinds(root_of(ground), PLANTS):
        row = column.row(align=True)
        item = ground.plants.get(name)
        is_shown = item is not None and canvas is not None and canvas == item.mask
        row.operator('ground.paint_plants', text=name, icon='BRUSH_DATA', depress=is_shown).plant = name
        if is_shown and item.unpainted:
            back = row.operator('ground.paint_plants', text='As It Grows', icon='LOOP_BACK')
            back.plant, back.is_back = name, True


def draw_over(layout, context, ground, canvas):
    row = layout.row(align=True)
    is_shown = canvas is not None and canvas == ground.over.mask
    row.operator('ground.paint_over', icon='BRUSH_DATA', depress=is_shown)
    if is_shown:
        row.prop(context.tool_settings.image_paint.unified_paint_settings, 'color', text='')
        row.operator('ground.paint_over', text='Take Away', icon='LOOP_BACK').is_back = True


class GROUND_PT_ground(bpy.types.Panel):
    bl_label = 'Ground'
    bl_space_type = 'VIEW_3D'
    bl_region_type = 'UI'
    bl_category = 'Ground'

    def draw(self, context):
        layout = self.layout
        layout.operator('ground.open', icon='FILE_FOLDER')
        layout.operator('ground.import_tiles', icon='IMPORT')
        obj = ground_object()
        if obj is None:
            return
        ground = obj.jettison_ground
        layout.operator('ground.save', icon='FILE_TICK')
        layout.operator('ground.show', text='Close the Game' if running else 'Show in Game', icon='PLAY', depress=bool(running))
        for problem in stopped:
            layout.label(text=problem, icon='ERROR')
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
        draw_plants(layout, ground, canvas)
        layout.operator('ground.paint_holes', icon='HOLDOUT_ON', depress=canvas is not None and canvas == ground.holes.mask)
        draw_over(layout, context, ground, canvas)
        for problem in filter(None, ground.unread.split('\n')):
            layout.label(text=problem, icon='ERROR')


def draw_marks(column, obj):
    # What there is between the selected nodes, and may be.
    stretches = selected_stretches(obj)
    if not stretches:
        column.label(text='Select two nodes for a bridge, a tunnel or posts')
        return
    column.label(text='Between the selected nodes')
    marks = marks_and_banks(obj.jettison_road, points_of(obj))
    root = root_of(ground_object().jettison_ground)
    for keys in (*((key,) for key in ONE), ('left', 'right')):
        for name in kinds(root, keys[0]):
            row = column.row(align=True)
            for key in keys:
                is_there = all(has_mark(marks[index][0], key, name) for index in stretches)
                button = row.operator(
                    'ground.mark', text=f'{name}, {key}', icon='CHECKBOX_HLT' if is_there else 'CHECKBOX_DEHLT',
                    depress=is_there)
                button.key, button.name = key, name


class GROUND_PT_roads(bpy.types.Panel):
    bl_label = 'Roads'
    bl_parent_id = 'GROUND_PT_ground'
    bl_space_type = 'VIEW_3D'
    bl_region_type = 'UI'

    @classmethod
    def poll(cls, context):
        return ground_object() is not None

    def draw(self, context):
        layout = self.layout
        ground = ground_object().jettison_ground
        active = context.active_object
        layout.operator('ground.new_road', icon='ADD')
        for problem in filter(None, ground.roads_wrong.split('\n')):
            layout.label(text=problem, icon='ERROR')
        roads = road_objects()
        column = layout.column(align=True)
        for obj in roads:
            column.operator(
                'ground.road', text=obj.jettison_road.file, icon='CURVE_BEZCURVE', depress=obj == active).name = obj.name
        if active in roads:
            road = active.jettison_road
            if context.mode == 'EDIT_CURVE':
                column = layout.column(align=True)
                column.label(text='Selected nodes')
                for name in ('width', 'bank', 'slope'):
                    column.prop(road, name)
                column.operator('ground.set_down', icon='TRIA_DOWN_BAR')
                draw_marks(layout.column(align=True), active)
            column = layout.column()
            column.label(text='The whole road')
            column.prop(road, 'file')
            for name in ('material', 'shoulder'):
                column.prop_search(road, name, ground, 'materials')
            for name in ('strip', 'repeat', 'steepest', 'most_bank', 'closed'):
                column.prop(road, name)
        modifier = ground_object().modifiers.get(ROADS)
        if modifier:
            layout.prop(modifier, 'show_viewport', text='Show Roads')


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
    for item in masks_of(obj.jettison_ground) if obj else ():
        if item.mask and item.mask.is_dirty:
            item.mask.pack()


CLASSES = (
    GroundMaterial, GroundPlants, Ground, Road, GroundPreferences, GROUND_OT_open, GROUND_OT_import, GROUND_OT_sculpt, GROUND_OT_paint, GROUND_OT_paint_plants, GROUND_OT_paint_over,
    GROUND_OT_paint_holes, GROUND_OT_add_material, GROUND_OT_new_road, GROUND_OT_road, GROUND_OT_set_down, GROUND_OT_mark, GROUND_OT_save,
    GROUND_OT_show, GROUND_PT_ground, GROUND_PT_roads, GROUND_PT_folders)

# What Blender tells of, and what is done then.
HANDLERS = (('save_pre', keep_paint), ('depsgraph_update_post', follow_roads), ('undo_post', show_again),
            ('redo_post', show_again), ('load_post', show_again))


def register():
    atexit.register(stop_game)
    for each in CLASSES:
        bpy.utils.register_class(each)
    bpy.types.Object.jettison_ground = bpy.props.PointerProperty(type=Ground)
    bpy.types.Object.jettison_road = bpy.props.PointerProperty(type=Road)
    for name, handler in HANDLERS:
        getattr(bpy.app.handlers, name).append(handler)


def unregister():
    stop_game()
    atexit.unregister(stop_game)
    for name, handler in HANDLERS:
        getattr(bpy.app.handlers, name).remove(handler)
    del bpy.types.Object.jettison_ground, bpy.types.Object.jettison_road
    for each in reversed(CLASSES):
        bpy.utils.unregister_class(each)
