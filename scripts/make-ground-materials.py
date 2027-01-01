# Makes the ground materials' textures and the bench they are seen on, headless, no window:
#
#   blender -b --factory-startup --python scripts/make-ground-materials.py [-- <name>...]
#
# Seven that tile, grass, dirt, gravel, rock, concrete, tarmac and sand, and a road strip, each a colour, a normal
# and an orm map in source/test/content/textures/ground/<name>, and models/ground/ground-slabs.glb, a slab
# of each for scene/ground-materials.yaml. With names it makes those alone ("slabs" is the bench); the road
# strip is laid from the tarmac, so its name makes both.
#
# The grass is modelled, some hundred thousand blades that Cycles looks straight down on; the rest are heights
# built with numpy: stones cut from planes and dropped one by one onto what lies there, broken rock, a floated
# slab. Everything wraps, so a tile has no seam. The colour holds no light and no shadow; its alpha is the
# height, white at the surface and black at the depth DEPTH gives in metres, so relief only goes down.
#
# The seeds are fixed, so a machine makes the same images every run. Another processor may differ in a last
# bit, by Cycles' and the Fourier transforms' vector code, and the exporter's glb is not the same to the byte.
# The images are encoded by KTX-Software's ktx (in devenv), whose RDO is the same only on one thread (--uastc-rdo-m).
import os
import struct
import subprocess
import sys
import tempfile
import zlib
import bpy
import numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
CONTENT = os.path.join(ROOT, 'source', 'test', 'content')
FOLDER = os.path.join(CONTENT, 'textures', 'ground')
SIZE = 2048
# The heights are built at twice the size and averaged down, which is their anti-aliasing.
FINE = 2 * SIZE

# Metres a repeat, and metres from white to black in the height: the materials' files state both.
TILE = {'grass': 2.0, 'dirt': 2.0, 'gravel': 2.0, 'rock': 4.0, 'concrete': 4.0, 'tarmac': 2.0,
        'sand': 2.0}
DEPTH = {'grass': 0.06, 'dirt': 0.03, 'gravel': 0.05, 'rock': 0.16, 'concrete': 0.012, 'tarmac': 0.008,
         'road-strip': 0.04, 'sand': 0.03}
# The strip is 8 m across, two lanes of 3.65 and its broken edges, and 16 m along.
STRIP_WIDE, STRIP_LONG = 8.0, 16.0

# The mean colour, linear luminance, each must have: the measured range of the real surface.
ALBEDO = {'grass': (0.05, 0.15), 'dirt': (0.10, 0.25), 'gravel': (0.15, 0.35), 'rock': (0.15, 0.35),
          'concrete': (0.25, 0.40), 'tarmac': (0.05, 0.10), 'road-strip': (0.05, 0.12),
          'sand': (0.20, 0.45)}
LUMINANCE = np.array([0.2126, 0.7152, 0.0722], np.float32)


def smooth(a, b, x):
	t = np.clip((x - a) / (b - a), 0.0, 1.0)
	return t * t * (3.0 - 2.0 * t)


def mix(a, b, t):
	return a + (b - a) * (t[..., None] if np.ndim(a) > np.ndim(t) or np.ndim(b) > np.ndim(t) else t)


def rgb(*c):
	return np.array(c, np.float32)


# Noise that wraps, its mean 0 and its deviation 1: white noise with only the wavelengths between two, in
# metres, kept, each octave weaker by the slope. Stretch lengthens it along the image's height.
def noise(rng, metres, short, long, slope=1.0, size=FINE, stretch=1.0):
	white = np.fft.rfft2(rng.standard_normal((size, size), np.float32))
	fy = np.fft.fftfreq(size, metres / size)[:, None] * stretch
	fx = np.fft.rfftfreq(size, metres / size)[None, :]
	f = np.hypot(fx, fy)
	f[0, 0] = 1.0
	band = f ** -slope * np.exp(-(f * short) ** 2) * (1.0 - np.exp(-(f * long) ** 2))
	band[0, 0] = 0.0
	out = np.fft.irfft2(white * band, (size, size)).astype(np.float32)
	return out / out.std()


# A stone: the planes round it, as the heights of its top and its underside over a patch of texels.
def stone(rng, across, flat, facets, texel):
	lengths = across * 0.5 * np.array([1.0, rng.uniform(0.65, 0.95), flat * rng.uniform(0.8, 1.2)])
	normals = rng.standard_normal((facets, 3))
	normals /= np.linalg.norm(normals, axis=1)[:, None]
	distances = rng.uniform(0.66, 1.0, facets)
	turn, lean, way = rng.uniform(0, 2 * np.pi), rng.normal(0, 0.22), rng.uniform(0, 2 * np.pi)
	def about_z(a):
		return np.array([[np.cos(a), -np.sin(a), 0], [np.sin(a), np.cos(a), 0], [0, 0, 1]])
	leaned = np.array([[1, 0, 0], [0, np.cos(lean), -np.sin(lean)], [0, np.sin(lean), np.cos(lean)]])
	rotation = about_z(way) @ leaned @ about_z(turn)
	planes = normals / lengths @ rotation.T
	half = int(np.ceil(lengths.max() * 1.05 / texel)) + 1
	at = np.arange(-half, half + 1) * texel
	x, y = np.meshgrid(at, at)
	# The ellipsoid the planes cut, which wears the corners off: x'Qx = 1 solved for z.
	shape = rotation @ np.diag(lengths ** -2.0) @ rotation.T
	b = shape[0, 2] * x + shape[1, 2] * y
	c = shape[0, 0] * x * x + 2 * shape[0, 1] * x * y + shape[1, 1] * y * y - 1.0
	root = np.sqrt(np.maximum(b * b - shape[2, 2] * c, 0.0))
	inside = b * b - shape[2, 2] * c > 0.0
	top, under = (-b + root) / shape[2, 2], (-b - root) / shape[2, 2]
	for (px, py, pz), d in zip(planes, distances):
		z = (d - px * x - py * y) / (pz if abs(pz) > 1e-3 else 1e-3)
		if pz > 0:
			top = np.minimum(top, z)
		else:
			under = np.maximum(under, z)
	return top.astype(np.float32), under.astype(np.float32), inside & (top > under)


# Stones dropped one at a time, each at the lowest of so many places tried, resting on what is under it but
# sunk by a share of its thickness. Heights is changed; the stone at each texel is returned, or -1.
def drop(rng, heights, metres, count, sizes, flat, sink, tries, facets=14, kinds=300, into=None, first=0):
	size = heights.shape[0]
	texel = metres / size
	owners = np.full(heights.shape, -1, np.int32) if into is None else into
	shapes = []
	for _ in range(kinds):
		shapes.append(stone(rng, sizes(rng), flat, facets, texel))
	order = rng.integers(0, kinds, count)
	places = rng.integers(0, size, (count, tries, 2))
	turns = rng.integers(0, 8, count)
	for index in range(count):
		top, under, inside = (np.rot90(a, turns[index] % 4) for a in shapes[order[index]])
		if turns[index] > 3:
			top, under, inside = top[::-1], under[::-1], inside[::-1]
		half = top.shape[0] // 2
		coarse = max(1, half // 6)
		offsets = np.arange(-half, half + 1)
		best = None
		for y, x in places[index]:
			rows, columns = (y + offsets[::coarse]) % size, (x + offsets[::coarse]) % size
			rest = np.where(inside[::coarse, ::coarse],
			                heights[rows[:, None], columns] - under[::coarse, ::coarse], -1e9).max()
			if best is None or rest < best[0]:
				best = (rest, y, x)
		rest, y, x = best
		z = top + rest - sink * (top.max() - under.min())
		rows, columns = ((y + offsets) % size)[:, None], (x + offsets) % size
		there = heights[rows, columns]
		shown = inside & (z > there)
		heights[rows, columns] = np.where(shown, z, there)
		owners[rows, columns] = np.where(shown, first + index, owners[rows, columns])
	return owners


# Which of side by side jittered points is nearest to each texel, and how far the edge with the next is, in
# metres; the texels moved by a warp first, so that no edge is straight. Wraps.
def cells(rng, metres, side, warp, size=FINE):
	points = rng.uniform(0.1, 0.9, (side, side, 2)).astype(np.float32)
	at = (np.arange(size, dtype=np.float32) + 0.5) * side / size
	y, x = at[:, None] + warp[0] * side / metres, at[None, :] + warp[1] * side / metres
	row, column = np.floor(y).astype(np.int32), np.floor(x).astype(np.int32)
	near, second = np.full((size, size), 9e9, np.float32), np.full((size, size), 9e9, np.float32)
	owner = np.zeros((size, size), np.int32)
	away = np.zeros((size, size, 2), np.float32)
	for j in (-1, 0, 1):
		for i in (-1, 0, 1):
			r, c = (row + j) % side, (column + i) % side
			dy, dx = y - (row + j + points[r, c, 0]), x - (column + i + points[r, c, 1])
			d = np.hypot(dx, dy)
			closer = d < near
			second = np.where(closer, near, np.minimum(second, d))
			near = np.where(closer, d, near)
			owner = np.where(closer, r * side + c, owner)
			away[closer] = np.stack([dy, dx], -1)[closer]
	return owner, (second - near) * 0.5 * metres / side, away * metres / side


# A colour with a share of its slow changes of brightness taken out, those longer than so many metres, which
# line up from tile to tile when many are seen at once.
def evened(colour, metres, longest, share):
	size = colour.shape[0]
	f = np.hypot(np.fft.fftfreq(size, metres / size)[:, None], np.fft.rfftfreq(size, metres / size)[None, :])
	light = np.log(np.maximum(colour @ LUMINANCE, 1e-4))
	slow = np.fft.irfft2(np.fft.rfft2(light) * np.exp(-(f * longest) ** 2), light.shape)
	return colour * np.exp(share * (slow.mean() - slow)).astype(np.float32)[..., None]


def halved(a):
	return a.reshape(a.shape[0] // 2, 2, a.shape[1] // 2, 2, -1).mean((1, 3)).squeeze()


# The normals of a height in metres, +Y up the image, glTF's convention.
def normals_of(heights, texel):
	dx = (np.roll(heights, -1, 1) - np.roll(heights, 1, 1)) / (2 * texel)
	dy = (np.roll(heights, -1, 0) - np.roll(heights, 1, 0)) / (2 * texel)
	n = np.stack([-dx, dy, np.ones_like(dx)], -1)
	return n / np.linalg.norm(n, axis=-1, keepdims=True)


# How much of the sky each texel sees past the heights round it, weighed by the cosine.
def occlusion_of(heights, texel, reach):
	directions = 12
	steps = [s for s in (1, 2, 3, 5, 8, 12, 18, 27, 40) if s * texel <= reach]
	open_sky = np.zeros_like(heights)
	for k in range(directions):
		angle = 2 * np.pi * k / directions
		slope = np.zeros_like(heights)
		for step in steps:
			j, i = round(np.sin(angle) * step), round(np.cos(angle) * step)
			run = np.hypot(i, j) * texel
			slope = np.maximum(slope, (np.roll(heights, (-j, -i), (0, 1)) - heights) / run)
		open_sky += 1.0 / (1.0 + slope * slope)
	return open_sky / directions


# A colour, a normal and an orm map, from what a material makes at the images' size: linear colour,
# heights in metres with the surface at 0, unit normals and roughness.
def finish(name, colour, heights, normals, roughness, texel, reach, out):
	alpha = np.clip(1.0 + heights / DEPTH[name], 0.0, 1.0)
	occlusion = occlusion_of(np.maximum(heights, -DEPTH[name]), texel, reach)
	seen = alpha > 0.25 if name == 'road-strip' else np.ones_like(alpha, bool)
	colour = np.clip(colour, 0.0, 1.0)
	encoded = np.where(colour <= 0.0031308, colour * 12.92, 1.055 * colour ** (1 / 2.4) - 0.055)
	write(name, 'color', np.dstack([encoded, alpha]), out)
	# The orm maps, which are soft, and the strip's normals are kept at half the size.
	if name == 'road-strip':
		normals = halved(normals)
		normals /= np.linalg.norm(normals, axis=-1, keepdims=True)
	write(name, 'normal', normals * 0.5 + 0.5, out)
	write(name, 'orm', halved(np.dstack([occlusion, np.clip(roughness, 0.0, 1.0), np.zeros_like(alpha)])), out)
	check(name, colour, alpha, normals, seen)


# What a material must be to be used as the others are: as bright as the real one, its heights using their
# range, its slopes facing up on the whole, and no line where it meets itself.
def check(name, colour, alpha, normals, seen):
	mean = float((colour @ LUMINANCE)[seen].mean())
	low, high = np.percentile(alpha[seen], [0.2, 99.8])
	tilt = np.abs(normals[..., :2].mean((0, 1))).max()
	print('%s: albedo %.3f, height %.2f to %.2f, lean %.3f' % (name, mean, low, high, tilt))
	assert ALBEDO[name][0] <= mean <= ALBEDO[name][1], name + ': its colour is not the real surface\'s'
	assert high > 0.85 and (name == 'road-strip' or low < 0.4), name + ': its heights waste their range'
	assert tilt < 0.03, name + ': it leans'
	for plane in (colour @ LUMINANCE, alpha):
		for axis in (0, 1):
			steps = np.abs(np.roll(plane, -1, axis) - plane).mean(1 - axis)
			assert steps[-1] < 2.0 * steps.mean() + 1e-3, name + ': it has a seam'


def write(name, map_word, pixels, out):
	data = (np.clip(pixels, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8)
	def chunk(kind, body):
		body = kind + body
		return struct.pack('>I', len(body) - 4) + body + struct.pack('>I', zlib.crc32(body))
	height, width, channels = data.shape
	rows = np.hstack([np.zeros((height, 1), np.uint8), data.reshape(height, -1)])
	image = os.path.join(out, name + '-' + map_word + '.png')
	with open(image, 'wb') as file:
		file.write(b'\x89PNG\r\n\x1a\n')
		file.write(chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6 if channels == 4 else 2, 0, 0, 0)))
		file.write(chunk(b'IDAT', zlib.compress(rows.tobytes(), 1)) + chunk(b'IEND', b''))
	folder = os.path.join(FOLDER, name)
	os.makedirs(folder, exist_ok=True)
	texels = 'R8G8B8A8' if channels == 4 else 'R8G8B8'
	kind = 'SRGB' if map_word == 'color' else 'UNORM'
	subprocess.run(
	    ['ktx', 'create', '--format', texels + '_' + kind, '--assign-tf', 'srgb' if kind == 'SRGB' else 'linear',
	     '--generate-mipmap', *ENCODING[map_word], image,
	     os.path.join(folder, name + '-' + map_word + '.ktx2')], check=True)


# Basis Universal's small mode serves the colours and the orm maps; it has one colour a block, which breaks a
# normal map into squares (some 25 degrees out), so those take the large mode, six times the file.
BASIS_LZ = ['--encode', 'basis-lz', '--clevel', '2', '--qlevel']
ENCODING = {'color': [*BASIS_LZ, '192'], 'orm': [*BASIS_LZ, '128'],
            'normal': ['--encode', 'uastc', '--uastc-quality', '2', '--uastc-rdo', '--uastc-rdo-m', '--uastc-rdo-l', '10',
                       '--uastc-rdo-d', '32768', '--zstd', '20']}


# Each stone's own colour from a palette, and its own piece of a grain.
def stone_colours(rng, owners, count, palette, weights, spread, grain, strength):
	chosen = palette[rng.choice(len(palette), count, p=weights)]
	chosen = chosen * np.exp(rng.normal(0, spread, (count, 1))).astype(np.float32)
	size = owners.shape[0]
	at = np.arange(size)
	shift = rng.integers(0, size, (count, 2))
	own = np.maximum(owners, 0)
	grained = grain[(at[:, None] + shift[own, 0]) % size, (at[None, :] + shift[own, 1]) % size]
	return chosen[own] * np.exp(strength * grained)[..., None]


def gravel(out):
	rng, metres = np.random.default_rng(21), TILE['gravel']
	texel = metres / FINE
	heights = 0.002 * noise(rng, metres, 0.004, 0.2)
	small, large = 50000, 28000
	owners = drop(rng, heights, metres, small, lambda r: r.uniform(0.004, 0.011), 0.7, 0.25, 2)
	drop(rng, heights, metres, large, lambda r: np.clip(r.lognormal(np.log(0.021), 0.35), 0.01, 0.042), 0.62, 0.04,
	     8, into=owners, first=small)
	drop(rng, heights, metres, small, lambda r: r.uniform(0.003, 0.008), 0.7, 0.2, 5, into=owners,
	     first=small + large)
	grain = noise(rng, metres, 0.0008, 0.012, 0.6)
	palette = np.array([[0.27, 0.25, 0.225], [0.20, 0.195, 0.19], [0.36, 0.325, 0.275], [0.14, 0.14, 0.145],
	                    [0.30, 0.235, 0.175], [0.40, 0.385, 0.35]], np.float32)
	colour = stone_colours(rng, owners, 2 * small + large, palette, [0.3, 0.25, 0.18, 0.12, 0.1, 0.05], 0.18,
	                       grain, 0.13)
	surface = np.percentile(heights, 99.7)
	# Dust and grit fill the bottom.
	floor = surface - 0.8 * DEPTH['gravel'] + 0.002 * noise(rng, metres, 0.002, 0.05)
	dust = rgb(0.17, 0.135, 0.10) * np.exp(0.2 * noise(rng, metres, 0.001, 0.02, 0.5))[..., None]
	colour = mix(colour, dust, smooth(0.004, -0.001, heights - floor))
	heights = np.maximum(heights, floor) - surface
	heights += 0.00012 * grain
	normals = normals_of(heights, texel)
	n = halved(normals)
	finish('gravel', halved(colour), halved(heights), n / np.linalg.norm(n, axis=-1, keepdims=True),
	       halved(0.82 + 0.04 * grain), metres / SIZE, 0.03, out)


def dirt(out):
	rng, metres = np.random.default_rng(22), TILE['dirt']
	texel = metres / FINE
	lumps = noise(rng, metres, 0.012, 0.18, 1.3)
	fine = noise(rng, metres, 0.0012, 0.02, 1.0)
	heights = 0.0030 * lumps + 0.0011 * noise(rng, metres, 0.004, 0.05, 1.0) + 0.0005 * fine
	# Dried, it has shrunk apart here and there.
	warp = [0.012 * noise(rng, metres, 0.02, 0.2, 1.2) + 0.002 * noise(rng, metres, 0.003, 0.03) for _ in range(2)]
	_, edge, _ = cells(rng, metres, 14, warp)
	open_here = smooth(0.2, 1.4, noise(rng, metres, 0.1, 0.45))
	heights -= 0.007 * open_here * smooth(0.0035, 0.0004, edge)
	ground = heights.copy()
	crumbs, clods, pebbles = 45000, 1500, 1100
	owners = drop(rng, heights, metres, crumbs, lambda r: r.uniform(0.002, 0.007), 0.8, 0.45, 1, facets=9)
	drop(rng, heights, metres, clods, lambda r: np.clip(r.lognormal(np.log(0.011), 0.45), 0.006, 0.035), 0.7, 0.5, 2,
	     facets=10, into=owners, first=crumbs)
	drop(rng, heights, metres, pebbles, lambda r: np.clip(r.lognormal(np.log(0.007), 0.55), 0.003, 0.034), 0.6, 0.5, 2,
	     into=owners, first=crumbs + clods)
	earth = rgb(0.185, 0.128, 0.082)
	colour = earth * np.exp(0.16 * noise(rng, metres, 0.03, 0.3, 1.0) + 0.17 * fine)[..., None]
	# Paler where it stands proud and has dried.
	colour = mix(colour, rgb(0.27, 0.205, 0.145), 0.5 * smooth(-0.3, 1.8, lumps))
	stones = stone_colours(
	    rng, owners, crumbs + clods + pebbles, np.array([[0.19, 0.135, 0.09], [0.15, 0.10, 0.066], [0.25, 0.19, 0.135]],
	    np.float32), [0.5, 0.25, 0.25], 0.13, fine, 0.15)
	grey = stone_colours(
	    rng, owners, crumbs + clods + pebbles, np.array([[0.26, 0.24, 0.215], [0.34, 0.31, 0.27], [0.19, 0.18, 0.175]],
	    np.float32), [0.5, 0.25, 0.25], 0.15, fine, 0.08)
	# A pebble is dusted with the earth it lies in.
	stones = np.where((owners >= crumbs + clods)[..., None], mix(grey, earth, 0.4 + 0.1 * np.clip(fine, -2, 2)), stones)
	colour = evened(mix(colour, stones, smooth(0.0001, 0.0008, heights - ground)), metres, 0.12, 0.6)
	heights += 0.00025 * fine
	surface = np.percentile(heights, 99.7)
	heights -= surface
	n = halved(normals_of(heights, texel))
	finish('dirt', halved(colour), halved(heights), n / np.linalg.norm(n, axis=-1, keepdims=True),
	       halved(np.where(owners >= crumbs + clods, 0.78, 0.93)), metres / SIZE, 0.04, out)


# Dry sand trodden into hollows, with a few small stones and bits of shell.
def sand(out):
	rng, metres = np.random.default_rng(27), TILE['sand']
	texel = metres / FINE
	hollows = noise(rng, metres, 0.07, 0.3, 1.2)
	grain = noise(rng, metres, 0.0009, 0.006, 0.4)
	heights = 0.0042 * hollows + 0.0012 * noise(rng, metres, 0.015, 0.08, 1.0) + 0.0002 * grain
	ground = heights.copy()
	bits = 700
	owners = drop(rng, heights, metres, bits, lambda r: np.clip(r.lognormal(np.log(0.004), 0.5), 0.002, 0.016), 0.5, 0.5, 1)
	colour = rgb(0.42, 0.335, 0.215) * np.exp(
	    0.09 * noise(rng, metres, 0.04, 0.4, 1.0) + 0.13 * grain + 0.05 * np.clip(hollows, -2, 2))[..., None]
	stones = stone_colours(rng, owners, bits, np.array([[0.30, 0.27, 0.23], [0.62, 0.57, 0.48], [0.22, 0.19, 0.16]],
	                                                   np.float32), [0.5, 0.25, 0.25], 0.15, grain, 0.08)
	colour = mix(colour, stones, smooth(0.0001, 0.0006, heights - ground))
	heights -= np.percentile(heights, 99.7)
	n = halved(normals_of(heights, texel))
	finish('sand', halved(colour), halved(heights), n / np.linalg.norm(n, axis=-1, keepdims=True),
	       halved(0.92 + 0.02 * grain), metres / SIZE, 0.04, out)


def rock(out):
	rng, metres = np.random.default_rng(23), TILE['rock']
	texel = metres / FINE
	warp = [0.05 * noise(rng, metres, 0.08, 0.7, 1.5) + 0.006 * noise(rng, metres, 0.008, 0.1, 1.2) for _ in range(2)]
	heights = np.zeros((FINE, FINE), np.float32)
	tone = np.zeros_like(heights)
	cracks = np.zeros_like(heights)
	# Blocks broken from blocks, each block a plane that leans its own way.
	for side, high, lean, crack in ((6, 0.030, 0.16, 0.030), (17, 0.012, 0.20, 0.010), (46, 0.004, 0.18, 0.003),
	                                (130, 0.0012, 0.16, 0.0)):
		owner, edge, away = cells(rng, metres, side, warp)
		count = side * side
		up, slopes = rng.uniform(-1.7, 1.7, count).astype(np.float32) * high, rng.normal(0, lean, (count, 2)).astype(np.float32)
		heights += up[owner] + (slopes[owner] * away).sum(-1)
		gap = smooth(0.012 * 6 / side + 0.0015, 0.0005, edge) * smooth(-0.6, 0.8, noise(rng, metres, 0.1, 0.8))
		heights -= crack * gap
		cracks = np.maximum(cracks, gap * min(1.0, crack / 0.01))
		tone += rng.normal(0, 0.09, count).astype(np.float32)[owner]
	rough = noise(rng, metres, 0.003, 0.12, 1.5)
	fine = noise(rng, metres, 0.0015, 0.02, 0.8)
	heights += 0.0035 * rough + 0.0006 * fine
	colour = rgb(0.235, 0.225, 0.21) * np.exp(tone + 0.09 * rough + 0.13 * fine)[..., None]
	rust = smooth(0.7, 2.2, noise(rng, metres, 0.03, 0.5, 1.2) + 0.3 * fine)
	colour = mix(colour, colour * rgb(1.25, 0.95, 0.68), 0.7 * rust)
	# Lichen, in pale crusts on the high faces.
	proud = heights - heights.mean()
	crust = noise(rng, metres, 0.012, 0.16, 1.1) + 0.35 * fine + 8.0 * proud
	colour = mix(colour, rgb(0.36, 0.37, 0.30) * np.exp(0.12 * fine)[..., None], 0.75 * smooth(1.55, 2.1, crust))
	colour = mix(colour, rgb(0.13, 0.105, 0.08), 0.75 * cracks)
	heights -= np.percentile(heights, 99.7)
	n = halved(normals_of(heights, texel))
	finish('rock', halved(colour), halved(heights), n / np.linalg.norm(n, axis=-1, keepdims=True),
	       halved(0.84 + 0.05 * fine - 0.05 * rust), metres / SIZE, 0.08, out)


def concrete(out):
	rng, metres = np.random.default_rng(24), TILE['concrete']
	texel = metres / FINE
	at = (np.arange(FINE, dtype=np.float32) + 0.5) * texel
	fine = noise(rng, metres, 0.0015, 0.012, 0.5)
	# The broom's strokes across it, and the float's slow waves.
	broom = noise(rng, metres, 0.0026, 0.02, 0.4, stretch=22.0)
	heights = 0.00026 * broom + 0.00045 * noise(rng, metres, 0.05, 0.5, 1.2) + 0.0001 * fine
	# A sawn joint where the tile meets itself and half way, its lips chipped.
	chipped = 0.0022 * np.maximum(noise(rng, metres, 0.006, 0.06, 1.0) - 0.9, 0.0)
	half = metres / 2
	line = np.minimum(np.abs((at + half / 2) % half - half / 2)[:, None], np.abs((at + half / 2) % half - half / 2)[None, :])
	joint = smooth(0.0052, 0.0034, line - chipped)
	lip = smooth(0.012, 0.004, line - chipped)
	heights -= 0.0105 * joint + 0.0008 * lip
	# Small holes the air left.
	side = 90
	owner, _, away = cells(rng, metres, side, [np.zeros((1, 1), np.float32)] * 2)
	radius = np.where(rng.random(side * side) < 0.28, rng.uniform(0.001, 0.0042, side * side), 0.0).astype(np.float32)[owner]
	pit = np.clip(1.0 - np.hypot(away[..., 0], away[..., 1]) / np.maximum(radius, 1e-6), 0.0, 1.0) ** 0.5
	heights -= 0.0024 * pit
	mottled = noise(rng, metres, 0.004, 0.5, 0.75)
	stain = noise(rng, metres, 0.03, 0.7, 1.3) + 0.12 * mottled + 0.05 * fine
	# Hairs it has cracked in as it dried, short and few.
	warp = [0.05 * noise(rng, metres, 0.03, 0.4, 1.3) + 0.002 * noise(rng, metres, 0.004, 0.03) for _ in range(2)]
	_, edge, _ = cells(rng, metres, 7, warp)
	hair = smooth(0.0016, 0.0004, edge) * smooth(0.55, 1.1, noise(rng, metres, 0.08, 0.7))
	heights -= 0.0015 * hair
	colour = rgb(0.345, 0.335, 0.31) * np.exp(0.06 * mottled + 0.03 * broom + 0.06 * fine)[..., None]
	colour = mix(colour, colour * rgb(0.80, 0.78, 0.74), 0.5 * smooth(0.9, 1.4, stain))
	# The sand in it, showing where the paste has worn.
	sand = noise(rng, metres, 0.0016, 0.006, 0.0)
	colour = mix(colour, rgb(0.20, 0.185, 0.165), 0.45 * smooth(2.1, 3.0, sand))
	colour = mix(colour, rgb(0.46, 0.44, 0.40), 0.45 * smooth(2.1, 3.0, -sand))
	colour = mix(colour, rgb(0.13, 0.12, 0.10), 0.7 * hair)
	colour = mix(colour, rgb(0.20, 0.185, 0.16), 0.55 * pit)
	colour = mix(colour, rgb(0.11, 0.10, 0.085), 0.9 * joint)
	colour = mix(colour, colour * 0.86, 0.6 * smooth(0.05, 0.0, line))
	heights -= np.percentile(heights, 99.7)
	n = halved(normals_of(heights, texel))
	finish('concrete', halved(colour), halved(heights), n / np.linalg.norm(n, axis=-1, keepdims=True),
	       halved(0.78 + 0.05 * fine + 0.12 * joint - 0.05 * smooth(0.5, 2.2, stain)), metres / SIZE, 0.02, out)


# The tarmac at the heights' own size, for the strip as well.
def laid_tarmac(rng, metres):
	heights = 0.0008 * noise(rng, metres, 0.004, 0.1)
	small, large = 90000, 60000
	owners = drop(rng, heights, metres, large, lambda r: r.uniform(0.007, 0.0145), 0.7, 0.35, 3)
	drop(rng, heights, metres, small, lambda r: r.uniform(0.003, 0.007), 0.75, 0.3, 4, into=owners, first=large)
	# Rolled: what stands proud is pressed to one level, and the binder fills what is low.
	level = np.percentile(heights, 62) + 0.0004 * noise(rng, metres, 0.03, 0.4)
	fine = noise(rng, metres, 0.0011, 0.008, 0.5)
	pressed = np.where(heights > level, level + 0.12 * (heights - level), heights)
	binder = level - 0.0055 + 0.0006 * noise(rng, metres, 0.002, 0.02)
	pressed = np.maximum(pressed, binder) + 0.00012 * fine
	palette = np.array([[0.105, 0.105, 0.105], [0.075, 0.076, 0.08], [0.135, 0.13, 0.12], [0.10, 0.085, 0.075],
	                    [0.21, 0.20, 0.185]], np.float32)
	colour = stone_colours(rng, owners, small + large, palette, [0.36, 0.28, 0.2, 0.12, 0.04], 0.16, fine, 0.14)
	# The binder has worn off the tops alone.
	worn = smooth(-0.0012, 0.0004, pressed - level + 0.0004 * fine)
	colour = mix(rgb(0.036, 0.036, 0.038) * np.exp(0.15 * fine)[..., None], colour, 0.25 + 0.7 * worn)
	roughness = 0.90 - 0.10 * worn
	return colour, pressed - np.percentile(pressed, 99.5), roughness


def tarmac(out, strip):
	rng, metres = np.random.default_rng(25), TILE['tarmac']
	colour, heights, roughness = laid_tarmac(rng, metres)
	n = halved(normals_of(heights, metres / FINE))
	colour, small, roughness = halved(colour), halved(heights), halved(roughness)
	finish('tarmac', colour, small, n / np.linalg.norm(n, axis=-1, keepdims=True), roughness, metres / SIZE, 0.012, out)
	if strip:
		road_strip(colour, small, roughness, out)


def road_strip(colour, heights, roughness, out):
	rng = np.random.default_rng(26)
	texel = STRIP_WIDE / SIZE
	repeat = (int(STRIP_LONG / TILE['tarmac']), int(STRIP_WIDE / TILE['tarmac']))
	def laid(a):
		for _ in range(int(np.log2(STRIP_WIDE / TILE['tarmac']))):
			a = halved(a)
		return np.tile(a, repeat + (1,) * (a.ndim - 2))
	colour, heights, roughness = laid(colour), laid(heights), laid(roughness)
	long, wide = heights.shape
	# Noise over a square of the strip's length, its first half taken: it wraps along the road, and the road
	# does not wrap across.
	def road_noise(short, longest, slope=1.0, stretch=1.0):
		return noise(rng, STRIP_LONG, short, longest, slope, long, stretch)[:, :wide]
	across = np.abs((np.arange(wide, dtype=np.float32) + 0.5) * texel - STRIP_WIDE / 2)[None, :]
	along = (np.arange(long, dtype=np.float32) + 0.5)[:, None] * texel
	fine = road_noise(0.006, 0.05, 0.6)
	# Two wheels a lane press it smoother and darker, and leave oil between them.
	lane = 1.775
	track = np.exp(-((np.abs(across - lane) - 0.75) / 0.28) ** 2)
	oil = np.exp(-((across - lane) / 0.3) ** 2)
	shade = 0.06 * road_noise(0.05, 1.5, 1.1, 5.0) + 0.10 * track * (1 + 0.3 * road_noise(0.1, 2.0, 1.0, 4.0)) - 0.10 * oil
	colour = colour * np.exp(shade)[..., None]
	roughness = roughness - 0.07 * track
	# Lines of paint a tenth of a metre wide, worn off the high stones and in patches.
	PAINT_HALF, EDGE_AT, DASH, DASHES = 0.05, 3.5, 3.0, STRIP_LONG / 2
	ragged = 0.004 * fine
	edge_line = smooth(PAINT_HALF + 0.004, PAINT_HALF - 0.004, np.abs(across - EDGE_AT) + ragged)
	dash_end = DASH / 2 - np.abs(along % DASHES - DASHES / 2)
	middle = smooth(PAINT_HALF + 0.004, PAINT_HALF - 0.004, across + ragged) * smooth(-0.006, 0.006, dash_end + ragged)
	wear = 0.75 * road_noise(0.03, 0.8, 1.0) + 0.8 * fine + 260.0 * (heights - np.median(heights))
	paint = np.maximum(edge_line, middle) * (1.0 - 0.92 * smooth(0.4, 1.7, wear))
	dirty = np.exp(0.08 * road_noise(0.02, 0.5) + 0.05 * fine)[..., None]
	colour = mix(colour, rgb(0.47, 0.455, 0.41) * dirty, paint)
	roughness = mix(roughness, 0.62, paint)
	heights = heights + 0.0012 * paint
	# Cracks in the wheels' way, thin and short.
	warp = [0.10 * noise(rng, STRIP_LONG, 0.05, 1.0, 1.3, long) + 0.012 * noise(rng, STRIP_LONG, 0.01, 0.1, 1.0, long)
	        for _ in range(2)]
	_, edge, _ = cells(rng, STRIP_LONG, 12, warp, long)
	crack = smooth(0.0065, 0.002, edge[:, :wide]) * smooth(0.9, 1.6, road_noise(0.4, 3.0, 1.0) + 0.5 * track)
	colour = mix(colour, rgb(0.022, 0.022, 0.023), 0.85 * crack)
	heights = heights - 0.007 * crack
	# The edge is broken off in bites, the layer falling away to the ground it was laid on, and loose bits lie past it.
	bites = 0.08 * road_noise(0.07, 1.2, 1.1) + 0.016 * road_noise(0.02, 0.15, 1.0) + 0.004 * fine
	inside = 3.80 + np.minimum(bites, 0.13) - across
	crumbled = smooth(0.12, 0.0, inside)
	colour = mix(colour, colour * rgb(1.15, 1.02, 0.86), 0.6 * crumbled)
	heights = heights - 0.006 * crumbled - DEPTH['road-strip'] * smooth(0.012, -0.022, inside)
	bits = np.full((long, long), -1.0, np.float32)
	drop(rng, bits, STRIP_LONG, 9000, lambda r: r.uniform(0.02, 0.06), 0.7, 0.3, 1, kinds=60)
	near = smooth(-0.16, -0.01, inside) * (inside < 0.0)
	bits = bits[:, :wide] + 1.0
	loose = (bits > 0.004) & (near > 0.35 + 0.15 * fine)
	heights = np.where(loose, np.maximum(heights, -DEPTH['road-strip'] * 0.62 + 0.3 * bits), heights)
	heights = np.where(across > STRIP_WIDE / 2 - 2 * texel, -DEPTH['road-strip'], heights)
	heights -= np.percentile(heights[inside > 0.2], 99.8)
	normals = normals_of(np.maximum(heights, -DEPTH['road-strip']), texel)
	finish('road-strip', colour, heights, normals, roughness, texel, 0.04, out)


# Blades as one mesh, each a folded strip bent over as it grows: where every vertex is and its colour.
BLADE_STEPS = 6
def blades(rng, metres, count, lengths, widths, leans, bends, lift, colours, clumping):
	# Most of them in clumps.
	centres = rng.uniform(0, metres, (int(clumping * metres * metres), 2))
	roots = rng.uniform(0, metres, (count, 2))
	clumped = rng.random(count) < 0.72
	roots[clumped] = centres[rng.integers(0, len(centres), clumped.sum())] + rng.normal(0, 0.014, (clumped.sum(), 2))
	heading = rng.uniform(0, 2 * np.pi, count)
	length, width = rng.uniform(*lengths, count), rng.uniform(*widths, count)
	lean, bend = rng.uniform(*leans, count), rng.uniform(*bends, count)
	swerve = rng.normal(0, 0.5, count)
	base, tip = colours(roots)
	along = np.zeros((count, 3))
	along[:, :2] = roots
	along[:, 2] = rng.uniform(*lift, count)
	points, tints = [], []
	for step in range(BLADE_STEPS):
		t = step / (BLADE_STEPS - 1)
		angle = lean + bend * t
		way = heading + swerve * t
		ahead = np.stack([np.cos(way) * np.sin(angle), np.sin(way) * np.sin(angle), np.cos(angle)], -1)
		side = np.stack([-np.sin(way), np.cos(way), np.zeros(count)], -1)
		up = np.cross(ahead, side)
		half = (width * 0.5 * (1.0 - t ** 2.2) * (0.75 + 0.5 * t) + 0.0002)[:, None]
		# The fold: the midrib lies under the two edges.
		points += [along - side * half, along + up * half * 0.45, along + side * half]
		tint = base + (tip - base) * min(1.0, 1.6 * t)
		tints += [tint, tint * 1.12, tint]
		along = along + ahead * (length / (BLADE_STEPS - 1))[:, None]
		along[:, 2] = np.maximum(along[:, 2], 0.001)
	vertices = np.stack(points, 1).reshape(-1, 3)
	tint = np.stack(tints, 1).reshape(-1, 3)
	quads = []
	for step in range(BLADE_STEPS - 1):
		for s in (0, 1):
			a = 3 * step + s
			quads.append([a, a + 1, a + 4, a + 3])
	faces = (np.array(quads)[None] + np.arange(count)[:, None, None] * 3 * BLADE_STEPS).reshape(-1, 4)
	return vertices, tint, faces


def grass(out):
	rng, metres = np.random.default_rng(27), TILE['grass']
	# Patches a hand or two across, some drier and paler: many and alike, so that none marks the tile.
	patches = noise(rng, metres, 0.05, 0.22, 0.5, 512)
	def patch(roots):
		at = (roots % metres * 512 / metres).astype(int) % 512
		return patches[at[:, 1], at[:, 0]][:, None]
	def straw(roots):
		count = len(roots)
		tone = np.exp(rng.normal(0, 0.3, (count, 1)))
		return rgb(0.105, 0.088, 0.042) * tone, rgb(0.15, 0.13, 0.062) * tone
	def green(roots):
		count, dry = len(roots), patch(roots)
		tone = np.exp(rng.normal(0, 0.26, (count, 1)) + 0.10 * dry)
		hue = rng.random((count, 1))
		tip = rgb(0.036, 0.088, 0.013) + (rgb(0.090, 0.146, 0.026) - rgb(0.036, 0.088, 0.013)) * hue ** 1.5
		tip = np.where(rng.random((count, 1)) < 0.07 + 0.05 * dry, rgb(0.18, 0.16, 0.07), tip) * tone
		return rgb(0.052, 0.080, 0.021) * tone, tip
	parts = [blades(rng, metres, 45000, (0.03, 0.07), (0.0014, 0.003), (1.2, 1.5), (0.0, 0.3), (0.001, 0.012), straw, 400),
	         blades(rng, metres, 95000, (0.03, 0.075), (0.002, 0.0042), (0.1, 0.8), (0.3, 1.5), (0.0, 0.004), green, 700)]
	vertices, tints, faces, start = [], [], [], 0
	for v, t, f in parts:
		vertices.append(v)
		tints.append(t)
		faces.append(f + start)
		start += len(v)
	vertices, tints, faces = np.concatenate(vertices), np.concatenate(tints), np.concatenate(faces)
	bpy.ops.wm.read_factory_settings(use_empty=True)
	mesh = bpy.data.meshes.new('blades')
	mesh.vertices.add(len(vertices))
	mesh.vertices.foreach_set('co', vertices.astype(np.float32).ravel())
	mesh.loops.add(faces.size)
	mesh.loops.foreach_set('vertex_index', faces.astype(np.int32).ravel())
	mesh.polygons.add(len(faces))
	mesh.polygons.foreach_set('loop_start', np.arange(0, faces.size, 4, dtype=np.int32))
	mesh.update(calc_edges=True)
	tint = mesh.attributes.new('tint', 'FLOAT_COLOR', 'POINT')
	tint.data.foreach_set('color', np.hstack([tints, np.ones((len(tints), 1))]).astype(np.float32).ravel())
	floor = bpy.data.meshes.new('floor')
	floor.from_pydata([(-1, -1, 0), (metres + 1, -1, 0), (metres + 1, metres + 1, 0), (-1, metres + 1, 0)], [], [(0, 1, 2, 3)])
	scene = bpy.context.scene
	# The tile and its neighbours, so that a blade that leaves one side comes in at the other.
	for j in (-1, 0, 1):
		for i in (-1, 0, 1):
			copy = bpy.data.objects.new('blades', mesh)
			copy.location = (i * metres, j * metres, 0.0)
			scene.collection.objects.link(copy)
	scene.collection.objects.link(bpy.data.objects.new('floor', floor))
	camera = bpy.data.objects.new('camera', bpy.data.cameras.new('camera'))
	camera.data.type = 'ORTHO'
	camera.data.ortho_scale = metres
	camera.location = (metres / 2, metres / 2, 1.0)
	scene.collection.objects.link(camera)
	scene.camera = camera
	scene.render.engine = 'CYCLES'
	scene.cycles.device = 'CPU'
	scene.cycles.samples = 48
	scene.cycles.seed = 0
	scene.cycles.use_adaptive_sampling = False
	scene.cycles.use_denoising = False
	scene.cycles.max_bounces = 0
	scene.render.resolution_x = scene.render.resolution_y = SIZE
	scene.render.image_settings.file_format = 'OPEN_EXR'
	scene.render.image_settings.color_depth = '32'
	scene.view_settings.view_transform = 'Raw'

	def look(show, soil):
		image = os.path.join(out, 'grass-' + show + '.exr')
		for target, source in ((mesh, show), (floor, soil)):
			material = bpy.data.materials.new(show)
			material.use_nodes = True
			nodes, links = material.node_tree.nodes, material.node_tree.links
			nodes.clear()
			emission, output = nodes.new('ShaderNodeEmission'), nodes.new('ShaderNodeOutputMaterial')
			links.new(emission.outputs[0], output.inputs['Surface'])
			if source == 'tint':
				node = nodes.new('ShaderNodeAttribute')
				node.attribute_name = 'tint'
				links.new(node.outputs['Color'], emission.inputs['Color'])
			elif source in ('Normal', 'Position'):
				node = nodes.new('ShaderNodeNewGeometry')
				# Emission holds nothing negative, and no normal seen from above is under -1.
				shifted = nodes.new('ShaderNodeVectorMath')
				shifted.operation = 'ADD'
				shifted.inputs[1].default_value = (1.0, 1.0, 1.0)
				links.new(node.outputs[source], shifted.inputs[0])
				links.new(shifted.outputs[0], emission.inputs['Color'])
			else:
				emission.inputs['Color'].default_value = (*source, 1.0)
			target.materials.clear()
			target.materials.append(material)
		scene.render.filepath = image
		bpy.ops.render.render(write_still=True)
		loaded = bpy.data.images.load(image)
		loaded.colorspace_settings.name = 'Non-Color'
		pixels = np.empty(SIZE * SIZE * 4, np.float32)
		loaded.pixels.foreach_get(pixels)
		return pixels.reshape(SIZE, SIZE, 4)[::-1, :, :3]

	colour = look('tint', (0.075, 0.052, 0.033))
	normals = look('Normal', 'Normal') - 1.0
	heights = look('Position', 'Position')[..., 2] - 1.0
	# A blade lets light through, which no map here says, so its slope is eased, or its far side draws black.
	normals[..., :2] *= 0.6
	normals /= np.maximum(np.linalg.norm(normals, axis=-1, keepdims=True), 1e-4)
	heights = heights - np.percentile(heights, 99.7)
	# Rougher than a blade is: from standing height a pixel holds many, leaning every way, and light off them
	# goes as wide. As smooth as one, a field has a pale shine towards the sun.
	finish('grass', colour, heights, normals, np.full_like(heights, 0.95), metres / SIZE, 0.03, out)


# The bench: a slab of each, its repeats laid from its corner, three each side of the strip, which is on dirt.
SLAB, SLAB_THICK, STRIP_LIFT = 8.0, 0.2, 0.01
def slabs():
	bpy.ops.wm.read_factory_settings(use_empty=True)
	def slab(name, material, x, y, wide, long, top, repeat):
		z = top - SLAB_THICK
		corners = [(x, y, top), (x + wide, y, top), (x + wide, y + long, top), (x, y + long, top)]
		faces = [(0, 1, 2, 3)]
		if repeat[0] != STRIP_WIDE:
			corners += [(a, b, z) for a, b, _ in corners]
			faces += [(0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)]
		mesh = bpy.data.meshes.new(name)
		mesh.from_pydata(corners, [], faces)
		uvs = mesh.uv_layers.new(name='unique').data
		for polygon in mesh.polygons:
			for loop in polygon.loop_indices:
				px, py, pz = mesh.vertices[mesh.loops[loop].vertex_index].co
				down = top - pz
				# A side goes on from the top's edge.
				u = px - x + (down if polygon.normal.x > 0.5 else -down if polygon.normal.x < -0.5 else 0.0)
				v = py - y + (down if polygon.normal.y > 0.5 else -down if polygon.normal.y < -0.5 else 0.0)
				uvs[loop].uv = (u / repeat[0], v / repeat[1])
		mesh.materials.append(bpy.data.materials.get(material) or bpy.data.materials.new(material))
		bpy.context.scene.collection.objects.link(bpy.data.objects.new(name, mesh))
	half = STRIP_WIDE / 2
	for index, name in enumerate(('grass', 'dirt', 'gravel', 'concrete', 'rock', 'tarmac')):
		row, column = divmod(index, 2)
		slab(name, name, half if column else -half - SLAB, row * SLAB, SLAB, SLAB, 0.0, (TILE[name], TILE[name]))
	slab('verge', 'dirt', -half, 0.0, STRIP_WIDE, 3 * SLAB, 0.0, (TILE['dirt'], TILE['dirt']))
	slab('road-strip', 'road-strip', -half, 0.0, STRIP_WIDE, 3 * SLAB, STRIP_LIFT, (STRIP_WIDE, STRIP_LONG))
	model = os.path.join(CONTENT, 'models', 'ground', 'ground-slabs.glb')
	os.makedirs(os.path.dirname(model), exist_ok=True)
	bpy.ops.export_scene.gltf(filepath=model, export_format='GLB', export_cameras=False, export_lights=False,
	                          export_animations=False, export_extras=False)


if __name__ == '__main__':
	wanted = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
	makers = {'grass': grass, 'dirt': dirt, 'gravel': gravel, 'rock': rock, 'concrete': concrete,
	          'sand': sand, 'tarmac': lambda out: tarmac(out, not wanted or 'road-strip' in wanted)}
	if 'road-strip' in wanted:
		wanted.append('tarmac')
	with tempfile.TemporaryDirectory() as scratch:
		for name, make in makers.items():
			if not wanted or name in wanted:
				make(scratch)
	if not wanted or 'slabs' in wanted:
		slabs()
