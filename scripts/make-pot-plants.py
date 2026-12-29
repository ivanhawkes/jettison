# Rebuilds the lounge's pot plants and their textures (source/test/content/groups/planter.yaml), in
# source/test/content/models/rooms and textures/rooms, with Blender, headless, no window:
#
#   blender -b --factory-startup --python scripts/make-pot-plants.py [-- textures|lily|fern|fig|leaf]
#
# pot-lily.glb is a peace lily, pot-fern.glb a sword fern and pot-fig.glb a weeping fig on three stems plaited together, as they
# are sold; pot-leaf.glb is one leaf of the first, upright, for scene/leaves.yaml. Each stands at its origin by where it comes
# out of the earth, in metres, and keeps off a wall 0.28 m behind it.
# A leaf's outline is its triangles', and its surface a cell of its plant's texture, some of them old. Each is on a small rig
# with one looping clip, Sway, of what an air vent does to it. The seeds are fixed: the same script makes the same files.
import importlib.util
import math
import os
import random
import sys

import bpy
import numpy
from mathutils import Matrix, Vector

# The rooms' own way of making a picture serves these.
spec = importlib.util.spec_from_file_location('rooms', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'make-room-models.py'))
rooms = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rooms)

UP = Vector((0.0, 0.0, 1.0))
# The turn that leaves no two of a row above each other.
GOLDEN = 2.39996
# Where the wall is behind a plant, along Blender's Y, less a hand's breadth.
WALL = 0.25
# The clip: its length in seconds, and how many keys a second.
SWAY_SECONDS, FPS = 12, 12
# A texture's cells across and up it, and how much of a cell its leaf fills, across and along.
CELLS = (4, 2)
FILLS_ACROSS, FILLS_ALONG = 0.90, 0.94
# How broad a leaf's rib is in its cell, as a share of the leaf's breadth: a stalk is painted by it.
RIB = 0.03
# How far along a fern's leaflet its points are.
PINNA = (0, 0.08, 0.48, 0.84, 1)
# One shorter than this share of the frond's longest is flat, without a fold: it is too small to show one.
FLAT_PINNA = 0.55


def lily_wide(t):
	return t ** 0.62 * (1 - t) ** 0.88 / 0.4286


def fern_wide(t):
	# Sword-shaped: an ear at its foot, hardly narrower for most of its length, and blunt.
	return min(1.0, (t / 0.08) ** 0.5) * (1 - 0.25 * t) * (1 - t ** 8) ** 0.7


def fig_wide(t):
	# Broad, and drawn out into a thin tip.
	return (t ** 0.75 * (1 - t) ** 1.05 + 0.030 * min(1.0, 12 * t) * (1 - t) ** 0.35) / 0.3745


class Plant:
	"""What a plant is made of: points held by its bones, and faces by the names of their materials."""

	def __init__(self):
		self.places, self.uvs, self.holds, self.faces, self.slots, self.bones = [], [], [], [], [], []

	def bone(self, name, head, tail, parent, swings):
		# Swings: how far it turns either way, in degrees.
		self.bones.append((name, Vector(head), Vector(tail), parent, swings))
		return name

	def point(self, place, uv, hold):
		self.places.append(Vector((place[0], min(place[1], WALL), place[2])))
		self.uvs.append(uv)
		self.holds.append(hold)
		return len(self.places) - 1

	def face(self, material, *corners):
		self.faces.append(corners)
		self.slots.append(material)

	def rows(self, material, rows):
		for low, high in zip(rows, rows[1:]):
			if len(high) == 1:
				for a, b in zip(low, low[1:]):
					self.face(material, a, b, high[0])
			elif len(low) == 1:
				for a, b in zip(high, high[1:]):
					self.face(material, low[0], b, a)
			else:
				for at in range(len(low) - 1):
					self.face(material, low[at], low[at + 1], high[at + 1], high[at])

	def tube(self, material, places, radii, uv, hold, sides=6, closed=True):
		# uv(ring, turn) and hold(ring) say what each ring has.
		side = None
		rows = []
		for at, place in enumerate(places):
			way = (places[min(at + 1, len(places) - 1)] - places[max(at - 1, 0)]).normalized()
			side = way.orthogonal().normalized() if side is None else (side - way * side.dot(way)).normalized()
			other = way.cross(side)
			rows.append([self.point(place + (side * math.cos(turn) + other * math.sin(turn)) * radii[at], uv(at, step / sides), hold(at))
			             for step, turn in ((step, 2 * math.pi * step / sides) for step in range(sides + 1))])
		if closed:
			rows.append([self.point(places[-1], uv(len(places) - 1, 0.5), hold(len(places) - 1))])
		self.rows(material, rows)

	def blade(self, material, spine, wide, shape, cell, hold, across=2, fold=0.0, ripple=None, tip=True):
		# A leaf along its spine, a list of (place, way to its side, way up from it), its breadth given by a shape of 0 to 1.
		rows = []
		count = len(spine) - 1
		for at, (place, side, up) in enumerate(spine):
			t = at / count
			if tip and at == count:
				rows.append([self.point(place, cell_uv(cell, 0.0, 1.0), hold(t))])
				continue
			half = wide * (shape(t) if t > 0 else 0.12)
			row = []
			for step in range(across + 1):
				s = 2 * step / across - 1
				rise = abs(s) * half * math.sin(fold) + (ripple(t, s) * half if ripple else 0.0)
				row.append(self.point(place + side * (s * half * math.cos(fold)) + up * rise,
				                      cell_uv(cell, s * (half / wide), t), hold(t)))
			rows.append(row)
		self.rows(material, rows)

	def export(self, name, strength):
		bpy.ops.wm.read_factory_settings(use_empty=True)
		scene = bpy.context.scene
		scene.render.fps = FPS
		mesh = bpy.data.meshes.new(name)
		mesh.from_pydata(self.places, [], self.faces)
		names = sorted(set(self.slots))
		for material in names:
			mesh.materials.append(bpy.data.materials.new(material))
		mesh.polygons.foreach_set('material_index', [names.index(slot) for slot in self.slots])
		mesh.polygons.foreach_set('use_smooth', [True] * len(self.faces))
		corners = numpy.zeros(len(mesh.loops), numpy.int32)
		mesh.loops.foreach_get('vertex_index', corners)
		mesh.uv_layers.new(name='UVMap').data.foreach_set('uv', numpy.array(self.uvs, numpy.float32)[corners].ravel())
		thing = bpy.data.objects.new(name, mesh)
		scene.collection.objects.link(thing)

		armature = bpy.data.armatures.new('Rig')
		rig = bpy.data.objects.new('Rig', armature)
		scene.collection.objects.link(rig)
		bpy.context.view_layer.objects.active = rig
		bpy.ops.object.mode_set(mode='EDIT')
		for bone, head, tail, parent, _ in self.bones:
			made = armature.edit_bones.new(bone)
			made.head, made.tail = head, tail
			if parent:
				made.parent = armature.edit_bones[parent]
		bpy.ops.object.mode_set(mode='POSE')
		groups = {bone[0]: thing.vertex_groups.new(name=bone[0]) for bone in self.bones}
		for index, hold in enumerate(self.holds):
			for bone, weight in hold:
				if weight > 0:
					groups[bone].add([index], weight, 'REPLACE')
		thing.modifiers.new('Rig', 'ARMATURE').object = rig
		thing.parent = rig

		rng = random.Random(name)
		rig.animation_data_create()
		rig.animation_data.action = bpy.data.actions.new('Sway')
		frames = SWAY_SECONDS * FPS
		# Two waves a bone and an axis, each a whole number of times a clip, and one that is the draught's own for them all.
		waves = {bone[0]: [[(share, rng.choice(times), rng.uniform(0, 2 * math.pi)) for share, times in ((0.6, (3, 4, 5)), (0.25, (6, 7, 8)))]
		                   for _ in range(2)] for bone in self.bones}
		for frame in range(frames + 1):
			phase = 2 * math.pi * (frame % frames) / frames
			gust = 0.75 + 0.25 * math.sin(phase * 2) + 0.15 * math.sin(phase * 3 + 1.0)
			for bone, head, _, _, swings in self.bones:
				pose = rig.pose.bones[bone]
				pose.rotation_mode = 'QUATERNION'
				turned = [sum(share * math.sin(times * phase + start) for share, times, start in axis) for axis in waves[bone]]
				lag = head.x * 2.0
				lean = 0.35 * math.sin(4 * phase - lag)
				degrees = [swings * strength * gust * (turn + lean) for turn in turned]
				pose.rotation_quaternion = (Matrix.Rotation(math.radians(degrees[0]), 3, 'X') @
				                            Matrix.Rotation(math.radians(degrees[1]), 3, 'Z')).to_quaternion()
				pose.keyframe_insert('rotation_quaternion', frame=frame)
		bpy.ops.object.mode_set(mode='OBJECT')
		scene.frame_start, scene.frame_end = 0, frames
		bpy.ops.export_scene.gltf(filepath=os.path.join(rooms.MODELS, name + '.glb'), export_format='GLB', export_yup=True,
		                          export_apply=False, export_animations=True, export_animation_mode='ACTIONS',
		                          export_optimize_animation_size=True)
		print(f'{name}: {len(self.faces)} faces, {len(self.places)} points, {len(self.bones)} bones')


def cell_uv(cell, s, t):
	column, row = cell % CELLS[0], cell // CELLS[0]
	return ((column + 0.5 + 0.5 * FILLS_ACROSS * s) / CELLS[0], (row + 0.5 + FILLS_ALONG * (t - 0.5)) / CELLS[1])


def bent(place, way, long, steps, droop, rng, loose=0.03):
	# The places along something that hangs by its own weight: droop is how far it turns down by its end, in radians.
	places, way = [Vector(place)], Vector(way).normalized()
	for step in range(steps):
		share = (step + 1) / steps
		level = Vector((way.x, way.y, 0.0))
		if level.length > 1e-3:
			down = math.atan2(way.z, level.length) - droop * 2 * share / steps
			down = max(down, math.radians(-86))
			way = level.normalized() * math.cos(down) + UP * math.sin(down)
		way = (way + Vector((rng.gauss(0, loose), rng.gauss(0, loose), rng.gauss(0, loose * 0.6)))).normalized()
		# What comes to the wall lies along it.
		if places[-1].y > WALL - 0.06 and way.y > 0:
			way = Vector((way.x + math.copysign(way.y * 0.8, way.x), -0.05, way.z)).normalized()
		places.append(places[-1] + way * long / steps)
	return places


def framed(places, roll=0.0, twist=0.0, up=None):
	# Each place with the way to a leaf's side there and the way up from it.
	spine = []
	for at, place in enumerate(places):
		way = (places[min(at + 1, len(places) - 1)] - places[max(at - 1, 0)]).normalized()
		if up is None:
			side = way.cross(UP)
			side = side.normalized() if side.length > 0.05 else way.orthogonal().normalized()
		else:
			side = way.cross(up).normalized()
		if spine and side.dot(spine[-1][3]) < 0:
			side = -side
		turn = Matrix.Rotation(roll + twist * at / (len(places) - 1), 3, way)
		spine.append((place, turn @ side, turn @ side.cross(way), side))
	return [frame[:3] for frame in spine]


def lily():
	rng = random.Random(11)
	plant = Plant()
	plant.bone('root', (0, 0, -0.04), (0, 0, 0.0), None, 0.0)
	crowns = [Vector((-0.075, 0.01, 0)), Vector((0.06, 0.035, 0)), Vector((0.015, -0.055, 0)), Vector((0.13, -0.02, 0))]
	leaves = 46
	for index in range(leaves):
		crown = crowns[index % len(crowns)]
		age = index / leaves
		azimuth = GOLDEN * index + rng.uniform(-0.3, 0.3)
		# Young ones stand up in the middle; the oldest are the lowest and hang over the rim.
		rise = math.radians(84 - 40 * age + rng.uniform(-6, 6))
		if math.sin(azimuth) > 0.3:
			rise = max(rise, math.radians(66))
		way = Vector((math.cos(azimuth) * math.cos(rise), math.sin(azimuth) * math.cos(rise), math.sin(rise)))
		size = rng.uniform(0.84, 1.12) * (0.72 + 0.4 * math.sin(math.pi * min(1.0, 0.25 + age * 0.8)))
		root = crown + Vector((math.cos(azimuth), math.sin(azimuth), 0)) * 0.016 + Vector((0, 0, -0.015))
		dead = index >= leaves - 2
		cell = 6 if dead else 5 if index in (leaves - 7, leaves - 4) else 4 if index % 9 == 5 and age > 0.4 else 3 if age < 0.13 else rng.randrange(3)
		stalk_long, long = 0.30 * size * rng.uniform(0.85, 1.15), 0.285 * size
		stalk = bent(root, way, stalk_long, 9, 0.30 + 0.45 * age + (0.7 if dead else 0), rng, 0.012)
		on = (stalk[-1] - stalk[-2]).normalized()
		droop = rng.uniform(1.0, 2.2) * (0.60 + 0.80 * age) + (0.6 if dead else 0)
		places = bent(stalk[-1], on, long * (0.8 if dead else 1), 16, droop, rng, 0.016)
		half = 0.056 * size * rng.uniform(0.88, 1.10) * (0.45 if dead else 1)
		name, blade = f'leaf-{index}', f'blade-{index}'
		plant.bone(name, stalk[0], stalk[-1], 'root', 0.55)
		plant.bone(blade, places[0], places[-1], name, 1.5)
		green = cell
		plant.tube('pot-lily', stalk, [0.0038 * size * (1 - 0.35 * at / 9) for at in range(10)],
		           lambda ring, turn: cell_uv(green, RIB * (2 * turn - 1), 0.10 + 0.5 * ring / 9), lambda ring: [(name, 1.0)], 6, False)
		waves, start = rng.uniform(1.6, 3.2), rng.uniform(0, 6)
		deep = rng.uniform(0.05, 0.16) * (2.5 if dead else 1)
		def ripple(t, s, waves=waves, start=start, deep=deep):
			return deep * s * s * math.sin(2 * math.pi * waves * t + start + (1.7 if s > 0 else 0)) * min(1, 5 * t)
		plant.blade('pot-lily', framed(places, rng.gauss(0, 0.30), rng.gauss(0, 0.45)), half, lily_wide, cell,
		            lambda t: [(name, max(0.0, 1 - t / 0.35)), (blade, min(1.0, t / 0.35))], 6, rng.uniform(0.22, 0.55) + (0.5 if dead else 0), ripple)
	# Three flowers over the leaves, a white sail behind a spike each.
	for index, (azimuth, long) in enumerate(((-1.2, 0.50), (-2.4, 0.43), (0.1, 0.46))):
		way = Vector((math.cos(azimuth) * 0.24, math.sin(azimuth) * 0.24, 1))
		stalk = bent(crowns[index] + Vector((0, 0, -0.015)), way, long, 12, 0.12, rng, 0.010)
		name = f'flower-{index}'
		plant.bone(name, stalk[0], stalk[-1], 'root', 0.9)
		hold = lambda _: [(name, 1.0)]
		plant.tube('pot-lily', stalk, [0.0026] * 13, lambda ring, turn: cell_uv(3, RIB * (2 * turn - 1), 0.1 + 0.6 * ring / 12), hold, 6, False)
		on = (stalk[-1] - stalk[-2]).normalized()
		out = Vector((math.cos(azimuth), math.sin(azimuth), 0))
		spike = [stalk[-1] + on * (0.006 + 0.044 * at / 26) for at in range(27)]
		plant.tube('pot-lily-flower', spike, [0.0058 * (1 + 0.16 * (-1) ** at) * (1 - 0.55 * (at / 26) ** 4) for at in range(27)],
		           lambda ring, turn: cell_uv(7, RIB * (2 * turn - 1), 0.1 + 0.8 * ring / 26), hold, 9)
		sail = [stalk[-1] + on * (0.120 * t) - out * (0.030 * math.sin(math.pi * min(1.0, t * 1.15)) - 0.012 * t * t) for t in (at / 14 for at in range(15))]
		plant.blade('pot-lily-flower', framed(sail, 0.0, rng.uniform(-0.3, 0.3), -out), 0.036, lily_wide, 7, hold, 6, -0.5)
	plant.export('pot-lily', 1.0)


def fern():
	rng = random.Random(23)
	plant = Plant()
	plant.bone('root', (0, 0, -0.04), (0, 0, 0.0), None, 0.0)
	fronds = 42
	for index in range(fronds):
		age = index / fronds
		azimuth = GOLDEN * index + rng.uniform(-0.25, 0.25)
		rise = math.radians(82 - 48 * age ** 0.8 + rng.uniform(-6, 6))
		if math.sin(azimuth) > 0.2:
			rise = max(rise, math.radians(68))
		out = Vector((math.cos(azimuth), math.sin(azimuth), 0))
		long = (0.30 + 0.24 * math.sin(math.pi * min(1.0, 0.15 + age * 0.85))) * rng.uniform(0.85, 1.15)
		steps = max(24, round(long / 0.0092))
		places = bent(out * rng.uniform(0.012, 0.045) + Vector((0, 0, -0.01)), out * math.cos(rise) + UP * math.sin(rise), long, steps,
		              rng.uniform(1.2, 2.2) * (0.7 + 0.6 * age), rng, 0.012)
		middle = steps * 45 // 100
		name, end = f'frond-{index}', f'tip-{index}'
		plant.bone(name, places[0], places[middle], 'root', 0.7)
		plant.bone(end, places[middle], places[-1], name, 1.7)

		def held(at, name=name, end=end, middle=middle, steps=steps):
			past = min(1.0, max(0.0, (at - middle * 0.6) / (middle * 0.8)))
			return [(name, 1 - past), (end, past)]

		old = index >= fronds - 3
		cell = 6 if index == fronds - 1 else 5 if old else 3 if age < 0.12 else rng.randrange(3)
		plant.tube('pot-fern', places[::2], [0.0014 * (1 - 0.75 * at / (steps // 2)) for at in range(len(places[::2]))],
		           lambda ring, turn: cell_uv(cell, RIB * (2 * turn - 1), 0.5), lambda ring: held(ring * 2), 4, False)
		spine = framed(places, rng.gauss(0, 0.2), rng.gauss(0, 0.5))
		widest = 0.042 * rng.uniform(0.88, 1.12) * (0.75 + 0.5 * long)
		raised = rng.uniform(0.05, 0.35)
		for at in range(round(steps * 0.10), steps):
			t = at / steps
			# Short at the foot, longest a third along, and drawn out to a point.
			reach = widest * min(1.0, 0.45 + (t - 0.10) * 4) * (1 - max(0.0, (t - 0.35) / 0.65) ** 1.7) + 0.004
			place, side, up = spine[at]
			on = (places[min(at + 1, steps)] - places[at - 1]).normalized()
			for sign in (-1, 1):
				# They stand by turns along the rib, and a few have gone.
				if rng.random() < (0.10 if old else 0.012):
					continue
				root = place + on * (0.0024 * sign)
				lean = 0.24 + 0.5 * t ** 3 + rng.gauss(0, 0.07)
				way = (side * sign * math.cos(lean) + on * math.sin(lean) + up * (raised + rng.gauss(0, 0.10))).normalized()
				face = (up + on * rng.gauss(-0.16, 0.10) + side * rng.gauss(0, 0.08)).normalized()
				curl = rng.uniform(0.10, 0.55) * (2.0 if old else 1.0)
				points = [root + way * reach * share - face * (reach * curl * share ** 2.2 * 0.6) for share in PINNA]
				own = 5 if cell < 3 and rng.random() < 0.006 else cell
				hold = held(at)
				half = 0.0080 * (0.55 + 0.45 * reach / widest) * rng.uniform(0.9, 1.1)
				rows = []
				for share, point in zip(PINNA, points):
					along = (points[-1] - points[0]).normalized()
					flat = along.cross(face).normalized() * sign
					if share in (0, 1):
						rows.append([plant.point(point, cell_uv(own, 0, share), hold)])
						continue
					# The ear at its foot is on the side towards the tip.
					broad = half * fern_wide(share)
					ear = 1.30 if share == PINNA[1] else 1.0
					wave = rng.gauss(0, 0.0010)
					rows.append([plant.point(point + flat * offset * broad * scale + face * (0.30 * broad * abs(offset) + wave * offset),
					                         cell_uv(own, offset * fern_wide(share), share), hold)
					             for offset, scale in ((-1, 1.0), (0, 1.0), (1, ear)) if offset or reach > FLAT_PINNA * widest])
				plant.rows('pot-fern', rows)
	plant.export('pot-fern', 1.0)


def fig():
	rng = random.Random(37)
	plant = Plant()
	plant.bone('root', (0, 0, -0.06), (0, 0, 0.02), None, 0.0)
	plant.bone('trunk', (0, 0, 0.0), (0, 0, 0.62), 'root', 0.10)
	plait, high, turns = 0.017, 0.60, 2.3
	bark_repeat = 0.30
	wood_hold = [('trunk', 1.0)]
	twigs = []

	def wood(places, radii, hold, sides):
		# The bark goes round a stem a whole number of times and up it by the metre.
		round_it = max(1, round(2 * math.pi * radii[0] / 0.09))
		length = [0.0]
		for a, b in zip(places, places[1:]):
			length.append(length[-1] + (b - a).length)
		plant.tube('pot-fig-bark', places, radii, lambda ring, turn: (turn * round_it, length[ring] / bark_repeat), hold, sides)

	leaders = []
	for stem in range(3):
		places, radii = [], []
		for step in range(45):
			z = -0.03 + (high + 0.03) * step / 44
			angle = 2 * math.pi * (stem / 3 + turns * max(z, 0) / high)
			near = plait * (1 + 0.6 * max(0.0, 1 - max(z, 0) / 0.05) * 0.5 + 0.10 * math.sin(7 * z + stem))
			places.append(Vector((math.cos(angle) * near, math.sin(angle) * near, z)))
			radii.append(0.0145 * (1 - 0.18 * step / 44) * (1 + 0.55 * max(0.0, 1 - max(z, 0) / 0.035) ** 2 + 0.05 * math.sin(step * 0.9 + stem * 2)))
		on = Vector((math.cos(2 * math.pi * stem / 3 + 0.7) * 0.42, math.sin(2 * math.pi * stem / 3 + 0.7) * 0.30, 1)).normalized()
		name = f'leader-{stem}'
		way = (places[-1] - places[-2]).normalized()
		first = len(places)
		for step in range(26):
			way = (way * 0.80 + on * 0.20 + Vector((rng.gauss(0, 0.05), rng.gauss(0, 0.05), 0.05))).normalized()
			places.append(places[-1] + way * 0.026)
			radii.append(0.0118 * (1 - 0.85 * (step + 1) / 26))
		plant.bone(name, places[first - 1], places[-1], 'trunk', 0.45)
		wood(places, radii, lambda ring, name=name, first=first: [('trunk', 1 - min(1, max(0, (ring - first + 4) / 8))), (name, min(1, max(0, (ring - first + 4) / 8)))], 10)
		leaders.append((name, places[first:]))

	def leafed(places, hold, every, start):
		travelled, turn = 0.0, 1
		for at in range(1, len(places)):
			travelled += (places[at] - places[at - 1]).length
			if at < start or travelled < every and at < len(places) - 1:
				continue
			travelled, turn = 0.0, -turn
			way = (places[at] - places[at - 1]).normalized()
			side = way.cross(UP)
			side = side.normalized() if side.length > 0.05 else way.orthogonal().normalized()
			last = at == len(places) - 1
			long = rng.uniform(0.052, 0.084)
			go = (way * (1.0 if last else 0.55) + side * turn * (0.1 if last else 0.8) + Vector((rng.gauss(0, 0.2), rng.gauss(0, 0.2), rng.gauss(-0.15, 0.2)))).normalized()
			stalk = bent(places[at], go, 0.014, 2, 0.5, rng, 0.05)
			blade = bent(stalk[-1], stalk[-1] - stalk[0], long, 6, rng.uniform(0.5, 1.5), rng, 0.03)
			pick = rng.random()
			cell = 5 if pick < 0.006 else 4 if pick < 0.03 else 3 if last or pick > 0.93 else rng.choice((0, 1, 2))
			plant.tube('pot-fig', stalk, [0.0008] * 3, lambda ring, turn: cell_uv(3, RIB * (2 * turn - 1), 0.4), lambda ring: hold(at), 3, False)
			plant.blade('pot-fig', framed(blade, rng.gauss(0, 0.45), rng.gauss(0, 0.35)), long * rng.uniform(0.20, 0.25), fig_wide, cell,
			            lambda t: hold(at), 2, rng.uniform(0.15, 0.6))

	count = 0
	for stem, (leader, along) in enumerate(leaders):
		for at in range(1, len(along), 2):
			t = at / (len(along) - 1)
			azimuth = GOLDEN * (count + 1) + rng.uniform(-0.3, 0.3)
			# Away from the other stems, and fewer towards the wall.
			outward = Vector((along[at].x, along[at].y, 0)).normalized()
			go = (Vector((math.cos(azimuth), math.sin(azimuth), 0)) + outward * 0.6 + Vector((0, -0.25, 0))).normalized()
			rise = rng.uniform(0.35, 0.9) + 0.6 * t
			long = rng.uniform(0.85, 1.15) * (0.15 + 0.24 * math.sin(math.pi * min(1, 0.30 + 0.72 * t)))
			branch = bent(along[at], go + UP * rise, long, 12, rng.uniform(1.2, 2.0), rng, 0.05)
			name = f'branch-{count}'
			count += 1
			plant.bone(name, branch[0], branch[-1], leader, 1.1)
			def hold(ring, name=name, leader=leader):
				share = min(1.0, (ring + 0.5) / 3)
				return [(leader, 1 - share), (name, share)]
			wood(branch, [0.0036 * (1 - 0.75 * ring / 12) for ring in range(13)], hold, 5)
			leafed(branch, hold, 0.021, 3)
			for step in range(2, 11, 2):
				sign = 1 if step % 4 else -1
				way = (branch[step + 1] - branch[step]).normalized()
				side = way.cross(UP)
				side = side.normalized() if side.length > 0.05 else way.orthogonal().normalized()
				twig = bent(branch[step], way * 0.7 + side * sign * 0.8 + UP * 0.15, long * rng.uniform(0.30, 0.55), 7, rng.uniform(1.2, 2.2), rng, 0.07)
				def twig_hold(_, held=hold(step)):
					return held
				wood(twig, [0.0015 * (1 - 0.5 * ring / 7) for ring in range(8)], twig_hold, 4)
				leafed(twig, twig_hold, 0.019, 1)
	plant.export('pot-fig', 1.0)


def leaf():
	plant = Plant()
	plant.bone('root', (0, 0, 0), (0, 0, 0.285), None, 0.0)
	spine = [(Vector((0, 0.02 * (at / 16) ** 2, 0.285 * at / 16)), Vector((1, 0, 0)), Vector((0, -1, 0))) for at in range(17)]
	plant.blade('pot-lily', spine, 0.056, lily_wide, 0, lambda t: [('root', 1.0)], 6, 0.2)
	plant.export('pot-leaf', 0.0)


# The textures.
def paint(asset, side, shape, metres, veins, leaves, rib):
	# A leaf a cell: its metres long and half its breadth, veins(t, s, rng) giving a height in metres and how much each place is a
	# vein, and leaves(cell, t, s, vein, noise) its colour.
	rooms.SIZE = side
	high, broad = side // CELLS[1], side // CELLS[0]
	colour, normal = numpy.zeros((side, side, 3)), numpy.zeros((side, side, 3))
	grain, soft, broadest = rooms.noise(0.2), rooms.noise(1.1), rooms.noise(1.7)
	long, half = metres
	for cell in range(CELLS[0] * CELLS[1]):
		column, row = cell % CELLS[0], cell // CELLS[0]
		# Rows go down from the top of the picture, and a leaf up it.
		window = (slice(side - (row + 1) * high, side - row * high), slice(column * broad, (column + 1) * broad))
		t = numpy.clip(0.5 + (0.5 - (numpy.arange(high) + 0.5) / high) / FILLS_ALONG, 0, 1)[:, None]
		y = ((numpy.arange(broad) + 0.5) / broad * 2 - 1)[None, :] / FILLS_ACROSS
		edge = numpy.maximum(numpy.vectorize(shape)(numpy.clip(t, 0.004, 0.996)), 0.02)
		s = numpy.clip(y / edge, -1.15, 1.15)
		height, vein = veins(t, s, y, cell)
		height = height + 0.000012 * grain[window] + 0.00005 * soft[window]
		ribbed = numpy.exp(-(y / rib) ** 2) * (1 - 0.4 * t)
		height = height - 0.0004 * ribbed
		step_x, step_y = 2 * half / FILLS_ACROSS / broad, long / FILLS_ALONG / high
		slope_x, slope_y = numpy.gradient(height, step_x, axis=1), -numpy.gradient(height, step_y, axis=0)
		way = numpy.stack([-slope_x, -slope_y, numpy.ones_like(height)], -1)
		normal[window] = way / numpy.linalg.norm(way, axis=-1, keepdims=True) * 0.5 + 0.5
		colour[window] = leaves(cell, t, numpy.abs(s), vein, ribbed, (grain[window], soft[window], broadest[window]))
	rooms.png(asset, 'color', rooms.srgb(numpy.clip(colour, 0, 1)))
	# Half as fine as the colour, which holds the fine detail: the ribs' slopes are broad.
	rooms.png(asset, 'normal', (normal[0::2, 0::2] + normal[1::2, 0::2] + normal[0::2, 1::2] + normal[1::2, 1::2]) / 4)


def mixed(colour, other, share):
	share = numpy.clip(share, 0, 1)[..., None]
	return colour * (1 - share) + numpy.array(other) * share


def aged(colour, cell, t, s, noise, yellow, brown, vein):
	# Old leaves go yellow from the edge and the tip in, the green staying longest by the rib and the veins, and brown where it has
	# been yellow longest. Any but a young one has a thin dry rim in places.
	grain, soft, broad = noise
	from_edge = s + 0.45 * numpy.clip((t - 0.74) / 0.26, 0, 1) + 0.10 * broad + 0.05 * soft
	if cell == 4:
		colour = mixed(colour, yellow, (from_edge - 0.88 + 0.12 * vein) / 0.22)
		colour = mixed(colour, brown, (from_edge - 1.10) / 0.06)
	elif cell == 5:
		colour = mixed(colour, yellow, (from_edge - 0.25 - 0.30 * vein) / 0.55)
		colour = mixed(colour, brown, (from_edge - 1.02 + 0.05 * grain) / 0.08)
	elif cell == 6:
		colour = mixed(numpy.ones_like(colour) * numpy.array(brown) * (1 + 0.22 * soft + 0.10 * grain)[..., None], numpy.array(yellow) * 0.6, 0.35 * vein + 0.12 * broad)
	elif cell < 3:
		colour = mixed(colour, yellow, (from_edge - 1.20) / 0.12)
		colour = mixed(colour, brown, (from_edge - 1.32) / 0.05)
	return colour


def lily_texture():
	def veins(t, s, y, cell):
		# They leave the rib slanting and turn to run along the edge to the tip.
		reach = numpy.abs(s)
		phase = 15.0 * (t - 0.10 * reach - 0.17 * reach ** 2) + (0.5 if cell % 2 else 0) + 0.3 * numpy.sign(s)
		off = numpy.abs((phase + 0.5) % 1 - 0.5)
		valley = numpy.exp(-(off / 0.10) ** 2)
		fine = numpy.exp(-((numpy.abs((phase * 5 + 0.5) % 1 - 0.5)) / 0.18) ** 2)
		fade = numpy.clip(s * s * 12, 0, 1) * numpy.clip((1.08 - reach) / 0.25, 0, 1)
		return (-0.0011 * valley * fade + 0.0007 * numpy.cos(2 * math.pi * off) * -fade - 0.00006 * fine * fade), (valley + 0.25 * fine) * fade

	def leaves(cell, t, s, vein, ribbed, noise):
		grain, soft, broad = noise
		greens = ((0.026, 0.068, 0.022), (0.030, 0.078, 0.022), (0.023, 0.060, 0.021), (0.070, 0.165, 0.030), (0.032, 0.078, 0.021), (0.050, 0.095, 0.022), (0.1, 0.06, 0.03), (0.72, 0.74, 0.62))
		colour = numpy.array(greens[cell]) * numpy.exp(0.10 * soft + 0.05 * grain + 0.10 * broad)[..., None]
		if cell == 7:
			colour = mixed(numpy.clip(numpy.array(greens[7]) * (1 + 0.02 * soft)[..., None], 0, 0.8), (0.33, 0.47, 0.18), 0.22 * vein + 0.6 * numpy.clip(0.16 - t, 0, 1) / 0.16 + 0.35 * numpy.clip(t - 0.93, 0, 1) / 0.07)
			return mixed(colour, (0.52, 0.47, 0.24), ribbed * 1.2)
		colour = mixed(colour, numpy.array(greens[cell]) * 1.45, 0.30 * vein)
		colour = aged(colour, cell, t, s, noise, (0.42, 0.34, 0.035), (0.150, 0.082, 0.032), vein)
		return mixed(colour, (0.20, 0.13, 0.06) if cell == 6 else (0.085, 0.160, 0.045), 0.75 * ribbed)

	paint('pot-lily', 2048, lily_wide, (0.285, 0.056), veins, leaves, 0.045)


def fern_texture():
	def veins(t, s, y, cell):
		phase = 13.0 * (t - 0.16 * numpy.abs(s)) + 0.5 * (s > 0)
		off = numpy.abs((phase + 0.5) % 1 - 0.5)
		valley = numpy.exp(-(off / 0.13) ** 2) * numpy.clip(s * s * 9, 0, 1)
		return -0.00012 * valley + 0.00018 * numpy.cos(2 * math.pi * phase) * numpy.clip(numpy.abs(s) - 0.55, 0, 1), valley

	def leaves(cell, t, s, vein, ribbed, noise):
		grain, soft, broad = noise
		greens = ((0.070, 0.165, 0.020), (0.060, 0.145, 0.019), (0.082, 0.180, 0.022), (0.125, 0.250, 0.030), (0.08, 0.16, 0.02), (0.11, 0.16, 0.02), (0.1, 0.06, 0.03), (0.07, 0.16, 0.02))
		colour = numpy.array(greens[cell]) * numpy.exp(0.12 * soft + 0.06 * grain + 0.08 * broad)[..., None]
		colour = mixed(colour, numpy.array(greens[cell]) * 1.5, 0.45 * vein)
		colour = aged(colour, cell, t, s, noise, (0.38, 0.30, 0.045), (0.170, 0.095, 0.040), vein)
		return mixed(colour, (0.085, 0.062, 0.022), 0.85 * ribbed)

	paint('pot-fern', 1024, fern_wide, (0.040, 0.0080), veins, leaves, 0.10)


def fig_texture():
	def veins(t, s, y, cell):
		# Many fine ones side by side, nearly square to the rib, met by one that runs along the edge.
		phase = 22.0 * (t - 0.10 * numpy.abs(s) ** 1.3) + 0.5 * (s > 0)
		off = numpy.abs((phase + 0.5) % 1 - 0.5)
		valley = numpy.exp(-(off / 0.14) ** 2) * (0.45 + 0.55 * (numpy.floor(phase + 0.5) % 2)) * (numpy.abs(s) < 0.90)
		along = numpy.exp(-((numpy.abs(s) - 0.90) / 0.025) ** 2)
		return -0.00005 * valley - 0.00005 * along, 0.7 * valley + 0.5 * along

	def leaves(cell, t, s, vein, ribbed, noise):
		grain, soft, broad = noise
		greens = ((0.042, 0.100, 0.019), (0.035, 0.085, 0.018), (0.050, 0.115, 0.020), (0.120, 0.230, 0.032), (0.050, 0.110, 0.02), (0.090, 0.130, 0.02), (0.1, 0.06, 0.03), (0.04, 0.10, 0.02))
		colour = numpy.array(greens[cell]) * numpy.exp(0.08 * soft + 0.04 * grain + 0.08 * broad)[..., None]
		colour = mixed(colour, numpy.array(greens[cell]) * 1.4, 0.35 * vein)
		colour = aged(colour, cell, t, s, noise, (0.46, 0.36, 0.035), (0.160, 0.090, 0.035), vein)
		return mixed(colour, (0.120, 0.190, 0.055), 0.7 * ribbed)

	paint('pot-fig', 1024, fig_wide, (0.070, 0.0155), veins, leaves, 0.05)

	# Bark: pale and grey, cracked fine along the stem, with rows of raised corky dashes across it. The picture's U goes round.
	rooms.SIZE = 1024
	fine, long, broad, dash = rooms.noise(0.6), rooms.noise(1.0, 0.15), rooms.noise(1.5), rooms.noise(0.5, 0.22)
	across = rooms.noise(0.7, 5.0)
	cork = numpy.clip((across - 1.35) / 0.5, 0, 1)
	crack = numpy.clip((-long - 0.9) / 0.7, 0, 1)
	bark = rooms.between((0.115, 0.095, 0.068), (0.235, 0.205, 0.160), 0.55 + 0.16 * broad + 0.12 * long + 0.08 * fine)
	bark = mixed(bark, (0.30, 0.25, 0.18), 0.65 * cork)
	bark = mixed(bark, (0.045, 0.036, 0.026), 0.55 * crack)
	bark = mixed(bark, (0.085, 0.105, 0.050), 0.35 * numpy.clip(broad - 0.8, 0, 1))
	rooms.png('pot-fig-bark', 'color', rooms.srgb(numpy.clip(bark, 0, 1)))
	rooms.png('pot-fig-bark', 'normal', rooms.normals(0.00010 * long + 0.00007 * fine + 0.00045 * cork - 0.00045 * crack, 0.20))


if __name__ == '__main__':
	wanted = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else ['textures', 'lily', 'fern', 'fig', 'leaf']
	if 'textures' in wanted:
		lily_texture()
		fern_texture()
		fig_texture()
	for plant in (lily, fern, fig, leaf):
		if plant.__name__ in wanted:
			plant()
