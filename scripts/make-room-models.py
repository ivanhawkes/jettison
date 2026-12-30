# Rebuilds the models and the textures of the two rooms (source/test/content/scene/two-rooms.yaml), a corridor and a
# lounge, in source/test/content/models/rooms and textures/rooms, with Blender, headless, no window:
#
#   blender -b --factory-startup --python scripts/make-room-models.py
#
# Everything is written in the engine's axes, metres, +Y up: a room's piece where it stands in the scene, a fitting or a
# piece of furniture about its own origin on the floor, its front to +Z, a lamp's fitting about its light. Each part
# is bevelled and mapped by the metre, its longest way along the texture's U, and its material is the library's of its
# name (materials/rooms). The textures' noise is of a fixed seed: the same script makes the same files.
import contextlib
import math
import os
import random
import struct
import zlib

import bmesh
import bpy
import numpy
from mathutils import Matrix, Vector

CONTENT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'source', 'test', 'content')
MODELS = os.path.join(CONTENT, 'models', 'rooms')
TEXTURES = os.path.join(CONTENT, 'textures', 'rooms')

# The metres one repeat of a material's texture covers, 1 where it is not said.
REPEAT = {'room-wood': 1.2, 'room-stone': 0.7, 'room-carpet': 0.5, 'room-fabric-blue': 0.25, 'room-fabric-rust': 0.25,
          'room-rubber': 0.25, 'room-cream': 2.0, 'room-grey': 2.0, 'room-frame': 2.0, 'room-steel': 2.0,
          'room-dark': 2.0, 'room-accent': 2.0, 'dirt': 2.0}
# Those whose pattern goes on from one part to the next; every other part has a place in its texture of its own.
UNBROKEN = {'room-rubber', 'room-carpet'}
# What turns by more than this keeps its edge; a bevel's faces turn by less.
SHARP = math.radians(50)

# The mark of a bevel's faces. They are mapped one repeat along, where the texture is the same, so that a flat face shares no
# corner with them. A coarser level of detail would otherwise join the two, and shade the whole of the flat by the bevel's normal.
ROUND = 1

# The engine's axes to Blender's.
TO_BLENDER = Matrix(((1, 0, 0), (0, 0, -1), (0, 1, 0)))

parts = []
placing = [Matrix.Identity(4)]


@contextlib.contextmanager
def placed(at=(0, 0, 0), turn=0.0, tilt=0.0):
	# What is made within is turned about Y, and tilted about X before that, and moved.
	placing.append(placing[-1] @ Matrix.Translation(at) @ Matrix.Rotation(turn, 4, 'Y') @ Matrix.Rotation(tilt, 4, 'X'))
	yield
	placing.pop()


def take(material, shape, soft=False):
	bmesh.ops.recalc_face_normals(shape, faces=shape.faces)
	shape.verts.index_update()
	places = [vertex.co.copy() for vertex in shape.verts]
	least, most = ([side(place[axis] for place in places) for axis in range(3)] for side in (min, max))
	longest = sorted(range(3), key=lambda axis: round(least[axis] - most[axis], 4))
	middle = placing[-1] @ ((Vector(least) + Vector(most)) / 2)
	shift = 0.0 if material in UNBROKEN else (middle.x * 7.31 + middle.y * 3.17 + middle.z * 5.53) % 1.0
	repeat = REPEAT.get(material, 1.0)
	faces, maps = [], []
	for face in shape.faces:
		across = max(range(3), key=lambda axis: abs(face.normal[axis]))
		u, v = (axis for axis in longest if axis != across)
		faces.append([vertex.index for vertex in face.verts])
		along = shift + face.material_index
		maps.append([(vertex.co[u] / repeat + along, vertex.co[v] / repeat + shift * 1.7) for vertex in face.verts])
	parts.append((material, [placing[-1] @ place for place in places], faces, maps, soft))
	shape.free()


def bevelled(shape, width, segments):
	if width > 0:
		bmesh.ops.recalc_face_normals(shape, faces=shape.faces)
		edges = [edge for edge in shape.edges if edge.calc_face_angle(0) > math.radians(20)]
		bmesh.ops.bevel(shape, geom=edges, offset=width, segments=segments, profile=0.5, affect='EDGES', material=ROUND)


def slab(material, outline, axis, span, bevel=0.006, segments=2):
	# An outline of the two axes other than its own, in their order, drawn out along that.
	shape = bmesh.new()
	ends = []
	for along in span:
		ends.append([shape.verts.new(Vector((*pair[:axis], along, *pair[axis:]))) for pair in outline])
	for end in ends:
		shape.faces.new(end)
	for at in range(len(outline)):
		after = (at + 1) % len(outline)
		shape.faces.new((ends[0][at], ends[0][after], ends[1][after], ends[1][at]))
	bevelled(shape, bevel, segments)
	take(material, shape)


def sheet(material, outline, axis, along):
	# An outline as slab takes it, of no thickness: a pane of glass, whose material is both of its surfaces.
	shape = bmesh.new()
	shape.faces.new([shape.verts.new(Vector((*pair[:axis], along, *pair[axis:]))) for pair in outline])
	take(material, shape)


def box(material, least, most, bevel=0.006, segments=2):
	slab(material, [(least[0], least[1]), (most[0], least[1]), (most[0], most[1]), (least[0], most[1])], 2,
	     (least[2], most[2]), min(bevel, 0.45 * min(b - a for a, b in zip(least, most))), segments)


def plate(material, foot, head, thick, span, bevel=0.005, grow=0.0):
	# A plate along Z whose face is the line from its foot to its head, (x, y), its thickness to the right of that way.
	foot, head = Vector(foot), Vector(head)
	way = (head - foot).normalized()
	back = Vector((way.y, -way.x)) * thick
	foot, head = foot - way * grow, head + way * grow
	slab(material, [foot, head, head + back, foot + back], 2, span, bevel)


def rounded(least, most, radius, steps=8):
	# A rectangle with round corners, anticlockwise.
	points = []
	for corner, (right, top) in enumerate(((1, 1), (0, 1), (0, 0), (1, 0))):
		middle = (most[0] - radius if right else least[0] + radius, most[1] - radius if top else least[1] + radius)
		points += [(middle[0] + radius * math.cos(angle), middle[1] + radius * math.sin(angle))
		           for angle in (math.pi / 2 * (corner + step / steps) for step in range(steps + 1))]
	return points


def circle(middle, radius, sides=64):
	return [(middle[0] + radius * math.cos(angle), middle[1] + radius * math.sin(angle))
	        for angle in (2 * math.pi * side / sides for side in range(sides))]


def ring(material, inner, outer, middle, axis, span, bevel=0.008):
	# What is between two outlines that each see their middle, drawn out along an axis, its rims bevelled.
	def way(point):
		return math.atan2(point[1] - middle[1], point[0] - middle[0]) % (2 * math.pi)

	def reach(outline, angle):
		ray = Vector((math.cos(angle), math.sin(angle)))
		best = 0.0
		for at, start in enumerate(outline):
			start = Vector(start) - Vector(middle)
			along = Vector(outline[(at + 1) % len(outline)]) - Vector(middle) - start
			turn = ray.x * along.y - ray.y * along.x
			if abs(turn) < 1e-9:
				continue
			share = (ray.y * start.x - ray.x * start.y) / turn
			if -1e-6 <= share <= 1 + 1e-6:
				best = max(best, (start.x * along.y - start.y * along.x) / turn)
		return best

	angles = []
	# The corners of both first, that none is cut; then as many between as keep the faces short.
	for angle in sorted(way(point) for outline in (inner, outer) for point in outline):
		if not angles or angle - angles[-1] > 1e-3:
			angles.append(angle)
	shape = bmesh.new()
	loops = []
	for angle in angles:
		near, far = reach(inner, angle), reach(outer, angle)
		cut = min(bevel, (far - near) / 3)
		loop = []
		for radius, along in ((near + cut, span[0]), (near + cut * 0.3, span[0] + bevel * 0.3), (near, span[0] + bevel),
		                      (near, span[1] - bevel), (near + cut * 0.3, span[1] - bevel * 0.3), (near + cut, span[1]),
		                      (far - cut, span[1]), (far, span[1] - bevel), (far, span[0] + bevel), (far - cut, span[0])):
			pair = (middle[0] + radius * math.cos(angle), middle[1] + radius * math.sin(angle))
			loop.append(shape.verts.new(Vector((*pair[:axis], along, *pair[axis:]))))
		loops.append(loop)
	join(shape, loops, True, (0, 1, 3, 4, 6, 8))
	take(material, shape)


def join(shape, loops, closed, rounds=()):
	for at in range(len(loops) if closed else len(loops) - 1):
		here, there = loops[at], loops[(at + 1) % len(loops)]
		for step in range(len(here)):
			after = (step + 1) % len(here)
			face = shape.faces.new((here[step], here[after], there[after], there[step]))
			face.material_index = ROUND if step in rounds else 0
	if not closed:
		shape.faces.new(loops[0])
		shape.faces.new(loops[-1])


def loft(material, sections):
	shape = bmesh.new()
	join(shape, [[shape.verts.new(point) for point in section] for section in sections], False)
	take(material, shape)


def rod(material, points, radius, sides=12):
	# A round bar through its points, mitred at each.
	points = [Vector(point) for point in points]
	sections = []
	side = None
	for at, point in enumerate(points):
		before = (point - points[at - 1]).normalized() if at else (points[1] - point).normalized()
		after = (points[at + 1] - point).normalized() if at + 1 < len(points) else before
		way = (before + after).normalized()
		side = way.orthogonal().normalized() if side is None else (side - way * side.dot(way)).normalized()
		other = way.cross(side)
		wide = radius / max(0.5, way.dot(before))
		sections.append([point + (side * math.cos(angle) + other * math.sin(angle)) * wide
		                 for angle in (2 * math.pi * step / sides for step in range(sides))])
	loft(material, sections)


def lathe(material, profile, at=(0, 0, 0), sides=48):
	# A profile of (radius, height), from the foot of its outside round to its end, about Y.
	loft(material, [[Vector(at) + Vector((radius * math.cos(angle), height, radius * math.sin(angle)))
	                 for angle in (2 * math.pi * side / sides for side in range(sides))]
	                for radius, height in ((max(radius, 0.001), height) for radius, height in profile)])


def disc(material, radius, low, high, at=(0, 0, 0), edge=0.008, sides=48):
	turns = [(radius - edge + edge * math.sin(angle), edge - edge * math.cos(angle))
	         for angle in (math.pi / 2 * step / 4 for step in range(5))]
	lathe(material, [(0, low), *((wide, low + up) for wide, up in turns),
	                 *((wide, high - up) for wide, up in reversed(turns)), (0, high)], at, sides)


def cushion(material, middle, size, radius=0.05, puff=0.015):
	# A box of round edges, its faces a little full.
	half = Vector(size) / 2
	turns, flats = 5, 8
	ways = []
	for reach in half:
		core = reach - radius
		edge = [core + radius * math.tan(math.pi / 4 * step / turns) for step in range(1, turns + 1)]
		ways.append([*(-out for out in reversed(edge)), *(core * (2 * step / flats - 1) for step in range(flats + 1)), *edge])
	steps = len(ways[0]) - 1
	shape = bmesh.new()
	bmesh.ops.create_cube(shape, size=2)
	bmesh.ops.subdivide_edges(shape, edges=shape.edges, cuts=steps - 1, use_grid_fill=True)
	for vertex in shape.verts:
		place = Vector([ways[axis][round((vertex.co[axis] + 1) / 2 * steps)] for axis in range(3)])
		full = [1 - (place[axis] / half[axis]) ** 2 for axis in range(3)]
		core = Vector([max(radius - half[axis], min(half[axis] - radius, place[axis])) for axis in range(3)])
		at = core + (place - core).normalized() * radius
		for axis in range(3):
			if full[axis] < 1e-6:
				at[axis] += math.copysign(puff * full[axis - 1] * full[axis - 2], place[axis])
		vertex.co = Vector(middle) + at
	take(material, shape, True)


def export(name):
	bpy.ops.wm.read_factory_settings(use_empty=True)
	names = sorted({material for material, *_ in parts})
	mesh = bpy.data.meshes.new(name)
	places, faces, slots, maps, flat = [], [], [], [], []
	for material, some, theirs, mapped, soft in parts:
		flat += [] if soft else range(len(places), len(places) + len(some))
		faces += [[index + len(places) for index in face] for face in theirs]
		slots += [names.index(material)] * len(theirs)
		maps += [pair for face in mapped for pair in face]
		places += [TO_BLENDER @ place for place in some]
	mesh.from_pydata(places, [], faces)
	for material in names:
		made = bpy.data.materials.new(material)
		made.use_backface_culling = True
		mesh.materials.append(made)
	mesh.polygons.foreach_set('material_index', slots)
	mesh.polygons.foreach_set('use_smooth', [True] * len(faces))
	mesh.uv_layers.new(name='UVMap').data.foreach_set('uv', [value for pair in maps for value in pair])
	mesh.set_sharp_from_angle(angle=SHARP)
	thing = bpy.data.objects.new(name, mesh)
	bpy.context.scene.collection.objects.link(thing)
	# But for a cushion's, a large face has its corners' normals its own way, and a bevel turns from one to the next.
	thing.vertex_groups.new(name='Flat').add(flat, 1.0, 'REPLACE')
	weighted = thing.modifiers.new('Weighted', 'WEIGHTED_NORMAL')
	weighted.keep_sharp = True
	weighted.vertex_group = 'Flat'
	os.makedirs(MODELS, exist_ok=True)
	bpy.ops.export_scene.gltf(filepath=os.path.join(MODELS, f'{name}.glb'), export_format='GLB', export_yup=True,
	                          export_apply=True, export_animations=False)
	print(f'{name}: {sum(len(face) - 2 for face in faces)} triangles')
	parts.clear()


# The corridor: a lining within two lengths of the station kit's hull (scene/two-rooms.yaml scales that to 1.625 m of radius
# about 1.15 m over the deck). A bay is BAY long about its origin, its frame at its -Z end.
BAY = 2.0
FRAME = 0.24
HULL = 1.6
AXIS = 1.15
DOOR = (1.1, 2.1)
DOOR_ROUND = 0.16
WALL = 0.36


def door_outline(grow=0.0):
	# A door's opening, its foot a little under the floor.
	return rounded((-DOOR[0] / 2 - grow, -0.02), (DOOR[0] / 2 + grow, DOOR[1] + grow), DOOR_ROUND + grow)


def service_hatch(side, foot, head, span):
	# A lid on the lower panel with two latches, and a louvred vent in the panel over it.
	plate('room-frame', foot, head, 0.02 * -side, span, 0.006)
	way = (Vector(head) - Vector(foot)).normalized()
	middle = (Vector(foot) + Vector(head)) / 2
	out = Vector((-side * way.y, side * way.x))
	for along in (span[0] + 0.12, span[1] - 0.12):
		at = middle + way * 0.14 + out * 0.012
		box('room-steel', (at.x - 0.014, at.y - 0.035, along - 0.022), (at.x + 0.014, at.y + 0.035, along + 0.022), 0.005)


def bay(service):
	z = [-BAY / 2, -BAY / 2 + FRAME, BAY / 2]
	clear = (z[1] + 0.008, z[2] - 0.008)
	halves = ((clear[0], (clear[0] + clear[1]) / 2 - 0.004), ((clear[0] + clear[1]) / 2 + 0.004, clear[1]))
	lining = [(1.06, -0.06), (1.30, 0.28), (1.47, 0.95), (1.34, 1.80), (0.90, 2.38), (0.5, 2.46)]
	section = [(0.93, -0.03), (1.15, 0.32), (1.30, 0.93), (1.30, 1.06), (1.20, 1.72), (0.80, 2.22)]
	behind = [(1.05, -0.03), (1.31, 0.29), (1.46, 0.93), (1.46, 1.06), (1.34, 1.78), (0.88, 2.37)]
	slab('room-frame', [*section, *((-x, y) for x, y in reversed(section)), *((-x, y) for x, y in behind),
	                    *reversed(behind)], 2, (z[0], z[1]), 0.014, 3)
	# The deck: a walk of studded rubber between two plates of steel, and a sill under the frame.
	for half in halves:
		box('room-rubber', (-0.44, -0.05, half[0]), (0.44, 0.0, half[1]), 0.004)
	box('room-steel', (-0.97, -0.05, z[0]), (0.97, 0.004, z[1]), 0.004)
	box('room-dark', (-1.06, -0.09, z[0]), (1.06, -0.05, z[2]), 0)
	# The ceiling's middle: blades under two pipes and a tray.
	for blade in range(16):
		along = clear[0] + 0.055 + blade * 0.11
		box('room-dark', (-0.5, 2.285, along - 0.005), (0.5, 2.335, along + 0.005), 0.002, 1)
	for x, radius in ((-0.3, 0.035), (-0.19, 0.022), (0.28, 0.05)):
		rod('room-steel', [(x, 2.40, z[0]), (x, 2.40, z[2])], radius)
	box('room-dark', (-0.51, 2.46, z[0]), (0.51, 2.48, z[2]), 0)
	for side in (-1, 1):
		def at(x, y):
			return side * x, y

		back = 0.02 * -side
		for here, there in zip(lining, lining[1:]):
			plate('room-dark', at(*here), at(*there), 0.02 * side, (z[0], z[2]), 0)
		box('room-dark', (min(side * 0.45, side * 0.975), -0.05, clear[0]), (max(side * 0.45, side * 0.975), -0.002, clear[1]),
		    0.004)
		plate('room-dark', at(1.00, 0.015), at(1.20, 0.30), -back, clear)
		box('room-steel', (min(side * 1.195, side * 1.26), 0.305, clear[0]), (max(side * 1.195, side * 1.26), 0.325, clear[1]), 0.004)
		# The wall's lower half, pressed in a field, or with a hatch in it.
		foot, head = at(1.235, 0.34), at(1.375, 0.90)
		plate('room-grey', foot, head, -back, clear)
		if service:
			service_hatch(side, at(1.247, 0.41), at(1.358, 0.84), (clear[0] + 0.16, clear[1] - 0.62))
			plate('room-dark', at(1.247, 0.41), at(1.358, 0.84), -back, (clear[1] - 0.5, clear[1] - 0.12), 0.004)
			for slat in range(8):
				share = (slat + 0.7) / 8.4
				x, y = 1.247 + share * 0.111, 0.41 + share * 0.43
				box('room-steel', (min(side * (x - 0.018), side * (x + 0.012)), y - 0.004, clear[1] - 0.49),
				    (max(side * (x - 0.018), side * (x + 0.012)), y + 0.004, clear[1] - 0.13), 0.002, 1)
		else:
			for half in halves:
				plate('room-grey', at(1.241, 0.40), at(1.360, 0.85), -back, (half[0] + 0.07, half[1] - 0.07), 0.007)
		# A channel at the hand's height, its rail in it.
		plate('room-dark', at(1.44, 0.89), at(1.44, 1.09), -back, clear, 0)
		for y in (0.905, 1.06):
			box('room-steel', (min(side * 1.372, side * 1.45), y, clear[0]), (max(side * 1.372, side * 1.45), y + 0.015, clear[1]), 0.004)
		ends = clear[0] + 0.10, clear[1] - 0.10
		rod('room-steel', [(side * 1.45, 0.99, ends[0]), (side * 1.40, 0.99, ends[0]), (side * 1.375, 0.99, ends[0] + 0.025),
		                   (side * 1.375, 0.99, ends[1] - 0.025), (side * 1.40, 0.99, ends[1]), (side * 1.45, 0.99, ends[1])], 0.016)
		for half in halves:
			plate('room-cream', at(1.366, 1.165), at(1.27, 1.735), -back, half)
			plate('room-accent', at(1.379, 1.088), at(1.3675, 1.157), -back, half, 0.004)
			plate('room-grey', at(1.255, 1.765), at(0.865, 2.245), -back, half)
			box('room-cream', (min(side * 0.515, side * 0.845), 2.285, half[0]), (max(side * 0.515, side * 0.845), 2.305, half[1]), 0.005)
		if service:
			# A conduit up the wall to a junction box.
			for grow, out in ((0.0, 1.272), (-0.012, 1.262)):
				box('room-frame', (min(side * out, side * 1.37), 1.40 - grow, clear[1] - 0.33 - grow),
				    (max(side * out, side * 1.37), 1.56 + grow, clear[1] - 0.19 + grow), 0.006, 3)
			rod('room-steel', [(side * 1.36, 1.09, clear[1] - 0.26), (side * 1.31, 1.39, clear[1] - 0.26)], 0.011)
	export('corridor-bay-service' if service else 'corridor-bay')


def door_plate(x, y, face, way):
	# What opens a door: a plate, its key and its light. Its face looks along Z by the sign given.
	box('room-frame', (x - 0.05, y - 0.09, min(face, face + way * 0.018)), (x + 0.05, y + 0.09, max(face, face + way * 0.018)), 0.006, 3)
	box('room-steel', (x - 0.03, y - 0.06, min(face, face + way * 0.026)), (x + 0.03, y + 0.0, max(face, face + way * 0.026)), 0.004)
	box('room-indicator', (x - 0.03, y + 0.035, min(face, face + way * 0.021)), (x + 0.03, y + 0.045, max(face, face + way * 0.021)), 0.002, 1)


def leaf(middle, z):
	# A door's leaf, of two pressed panels and a bar to push it by.
	left, right = middle - 0.56, middle + 0.56
	box('room-cream', (left, 0.0, z - 0.03), (right, 2.11, z + 0.03), 0.008)
	for low, high in ((0.18, 0.92), (1.10, 1.92)):
		slab('room-grey', rounded((left + 0.14, low), (right - 0.14, high), 0.06), 2, (z - 0.036, z + 0.036), 0.005)


def doorway():
	# The way from the corridor to the lounge, right through the wall between: Z from 0, the lounge's face, to WALL.
	middle = (0.0, 1.05)
	ring('room-grey', door_outline(0.02), circle((0, AXIS), HULL), middle, 2, (WALL - 0.05, WALL))
	ring('room-dark', door_outline(0.02), rounded((-0.8, -0.06), (0.8, 2.6), 0.02, 1), middle, 2, (0.02, WALL - 0.06), 0)
	ring('room-frame', door_outline(), door_outline(0.11), middle, 2, (-0.035, 0.13), 0.014)
	ring('room-frame', door_outline(), door_outline(0.11), middle, 2, (0.23, WALL + 0.035), 0.014)
	ring('room-cream', door_outline(0.115), [(-0.745, -0.02), (0.745, -0.02), (0.745, 2.7), (-0.745, 2.7)], middle, 2, (0.0, 0.02), 0.005)
	# The door stands open, its edge still in the way it slides.
	leaf(1.06, 0.18)
	box('room-steel', (-0.54, -0.05, -0.03), (0.54, 0.006, WALL + 0.03), 0.004)
	for groove in (0.155, 0.205):
		box('room-dark', (-0.54, 0.0, groove - 0.006), (0.54, 0.0075, groove + 0.006), 0.001, 1)
	door_plate(0.90, 1.12, WALL, 1)
	door_plate(-0.70, 1.12, 0.0, -1)
	export('doorway')


def corridor_end():
	# The far end, shut: the same door from the corridor's side. Its face is at Z 0, looking to -Z.
	middle = (0.0, 1.05)
	ring('room-grey', door_outline(0.02), circle((0, AXIS), HULL), middle, 2, (0.0, 0.05))
	ring('room-frame', door_outline(), door_outline(0.11), middle, 2, (-0.035, 0.12), 0.014)
	leaf(0.0, 0.08)
	box('room-dark', (-0.006, 0.0, 0.040), (0.006, 2.11, 0.052), 0)
	box('room-dark', (-0.9, -0.06, 0.13), (0.9, 2.4, 0.15), 0)
	box('room-steel', (-0.54, -0.05, -0.03), (0.54, 0.006, 0.10), 0.004)
	door_plate(-0.80, 1.12, 0.0, -1)
	export('corridor-end')


# The lounge: X from LEFT, the window's wall, to RIGHT, Z from 0, the door's wall, to -DEEP. Its ceiling is dropped round the
# edge.
LEFT, RIGHT, DEEP = -6.0, 3.0, 8.0
SOFFIT, CEILING, EDGE = 2.75, 3.20, 0.95


def wall(start, length, top=2.70, wide=1.0):
	# A run of wall, its face looking to +Z: a skirting, boards of wood to the rail, and panels over it.
	count = max(1, round(length / wide))
	each = length / count
	box('room-dark', (start, 0.0, -0.01), (start + length, 0.10, 0.014), 0.004)
	box('room-steel', (start, 0.925, 0.0), (start + length, 0.950, 0.034), 0.006)
	for at in range(count):
		low, high = start + at * each + 0.004, start + (at + 1) * each - 0.004
		box('room-wood', (low, 0.115, -0.01), (high, 0.915, 0.020), 0.005)
		box('room-cream', (low, 0.962, -0.01), (high, top, 0.014), 0.005)


def outer_wall(start, end, top=CEILING + 0.1):
	box('room-dark', (start, -0.12, -0.13), (end, top, -0.012), 0)


def lounge():
	wide = RIGHT - LEFT
	# The wall the door is in, looking to -Z.
	with placed((0, 0, 0), math.pi):
		wall(-RIGHT, RIGHT - 0.75)
		wall(0.75, -LEFT - 0.75)
		outer_wall(-RIGHT - 0.1, -0.76)
		outer_wall(0.76, -LEFT + 0.1)
		box('room-dark', (-0.76, 2.58, -0.13), (0.76, CEILING + 0.1, -0.012), 0)
	# The right side.
	with placed((RIGHT, 0, 0), -math.pi / 2):
		wall(-DEEP, DEEP)
		outer_wall(-DEEP - 0.1, 0.1)
		for post in (-5.33, -2.67):
			box('room-frame', (post - 0.07, 0.0, 0.0), (post + 0.07, SOFFIT, 0.055), 0.012, 3)
	# The far side, a niche of upright slats in it, their lamps behind a valance.
	with placed((0, 0, -DEEP)):
		wall(LEFT, 0.4)
		wall(-1.9, RIGHT + 1.9)
		outer_wall(LEFT - 0.1, RIGHT + 0.1)
		box('room-dark', (-5.6, 0.0, -0.01), (-1.9, 0.10, 0.014), 0.004)
		for slat in range(49):
			middle = -5.55 + slat * 0.075
			box('room-wood', (middle - 0.021, 0.115, -0.01), (middle + 0.021, 2.70, 0.030), 0.004)
		for post in (-5.64, -1.86):
			box('room-frame', (post - 0.05, 0.0, 0.0), (post + 0.05, SOFFIT, 0.20), 0.010, 3)
		box('room-frame', (-5.60, 2.50, 0.165), (-1.90, 2.76, 0.185), 0.006)
	# The window's side: three lights in deep frames, a bench under them.
	with placed((LEFT, 0, 0), math.pi / 2):
		wall(0.0, 0.8)
		wall(7.2, 0.8)
		outer_wall(-0.1, 0.8)
		outer_wall(7.2, DEEP + 0.1)
		box('room-dark', (0.8, -0.12, -0.36), (7.2, 0.46, -0.012), 0)
		box('room-dark', (0.8, 2.70, -0.36), (7.2, CEILING + 0.1, -0.012), 0)
		for post in (0.8, 7.2):
			box('room-dark', (post - 0.05, 0.4, -0.36), (post + 0.05, 2.75, -0.012), 0)
		light = (7.2 - 0.8) / 3
		for at in range(3):
			low, high = 0.8 + at * light, 0.8 + (at + 1) * light
			middle = ((low + high) / 2, 1.58)
			opening = rounded((low + 0.10, 0.54), (high - 0.10, 2.62), 0.22)
			ring('room-frame', opening, [(low, 0.44), (high, 0.44), (high, 2.75), (low, 2.75)], middle, 2, (-0.36, 0.03), 0.022)
			inset = rounded((low + 0.135, 0.575), (high - 0.135, 2.585), 0.19)
			ring('room-steel', inset, rounded((low + 0.09, 0.53), (high - 0.09, 2.63), 0.22), middle, 2, (-0.27, -0.21), 0.006)
			box('room-dark', (low + 0.02, 0.09, 0.02), (high - 0.02, 0.36, 0.30), 0)
			box('room-wood', (low + 0.003, 0.365, 0.0), (high - 0.003, 0.405, 0.44), 0.006)
			cushion('room-fabric-rust', ((low + high) / 2, 0.435, 0.225), (light - 0.05, 0.075, 0.40), 0.03, 0.006)
			for slat in range(5):
				box('room-dark', (low + 0.05, 0.12 + slat * 0.05, 0.30), (high - 0.05, 0.145 + slat * 0.05, 0.325), 0.004)
			box('room-wood', (low + 0.003, 0.0, 0.33), (low + 0.043, 0.365, 0.40), 0.005)
		box('room-wood', (7.157, 0.0, 0.33), (7.197, 0.365, 0.40), 0.005)
		box('room-dark', (0.8, 0.0, 0.0), (7.2, 0.09, 0.28), 0.004)
	# The floor of stone, a metre a tile, and a carpet let into it where one sits.
	box('room-dark', (LEFT - 0.1, -0.12, -DEEP - 0.1), (RIGHT + 0.1, -0.03, 0.05), 0)
	for x in range(int(wide)):
		for z in range(int(DEEP)):
			box('room-stone', (LEFT + x + 0.0015, -0.04, -z - 1 + 0.0015), (LEFT + x + 1 - 0.0015, 0.0, -z - 0.0015), 0)
	carpet = rounded((-5.35, -7.15), (-2.15, -2.45), 0.12)
	slab('room-carpet', carpet, 1, (-0.01, 0.010), 0.004)
	ring('room-steel', carpet, rounded((-5.37, -7.17), (-2.13, -2.43), 0.14), (-3.75, -4.8), 1, (-0.01, 0.008), 0.003)
	# The ceiling: a soffit round it, and beams over the middle with panels between.
	inner = [(LEFT + EDGE, -DEEP + EDGE), (RIGHT - EDGE, -DEEP + EDGE), (RIGHT - EDGE, -EDGE), (LEFT + EDGE, -EDGE)]
	outer = [(LEFT, -DEEP), (RIGHT, -DEEP), (RIGHT, 0.0), (LEFT, 0.0)]
	centre = ((LEFT + RIGHT) / 2, -DEEP / 2)
	ring('room-cream', inner, outer, centre, 1, (SOFFIT, SOFFIT + 0.03), 0.006)
	ring('room-frame', [(x + (0.05 if x > centre[0] else -0.05) * -1, z + (0.05 if z > centre[1] else -0.05) * -1) for x, z in inner],
	     inner, centre, 1, (SOFFIT - 0.02, SOFFIT + 0.06), 0.008)
	ring('room-cream', inner, outer, centre, 1, (SOFFIT + 0.06, CEILING + 0.02), 0)
	box('room-dark', (LEFT - 0.1, CEILING + 0.02, -DEEP - 0.1), (RIGHT + 0.1, CEILING + 0.12, 0.1), 0)
	across, along = RIGHT - LEFT - 2 * EDGE, DEEP - 2 * EDGE
	for x in range(6):
		for z in range(3):
			low = (LEFT + EDGE + across * x / 6, -DEEP + EDGE + along * z / 3)
			box('room-cream', (low[0] + 0.004, CEILING - 0.005, low[1] + 0.004),
			    (low[0] + across / 6 - 0.004, CEILING + 0.02, low[1] + along / 3 - 0.004), 0.005)
	for z in (1, 2):
		beam = -DEEP + EDGE + along * z / 3
		box('room-wood', (LEFT + EDGE - 0.02, CEILING - 0.17, beam - 0.05), (RIGHT - EDGE + 0.02, CEILING, beam + 0.05), 0.008)
	export('lounge')


def panes():
	# The window's glass, a pane a light, apart from the room so that the room is all opaque.
	with placed((LEFT, 0, 0), math.pi / 2):
		light = (7.2 - 0.8) / 3
		for at in range(3):
			low = 0.8 + at * light
			sheet('room-glass', rounded((low + 0.12, 0.56), (low + light - 0.12, 2.60), 0.2), 2, -0.24)
	export('lounge-panes')


def panel_fitting(name, length, width):
	# A flat lamp's frame and tray, the lens (the scene's) at Y 0 and the light shining down from it.
	edge = 0.022
	ring('room-frame', rounded((-length / 2, -width / 2), (length / 2, width / 2), 0.01, 3),
	     rounded((-length / 2 - edge, -width / 2 - edge), (length / 2 + edge, width / 2 + edge), 0.02, 3), (0, 0), 1, (-0.008, 0.05), 0.005)
	box('room-dark', (-length / 2 - 0.01, 0.02, -width / 2 - 0.01), (length / 2 + 0.01, 0.045, width / 2 + 0.01), 0)
	export(name)


def tube_fitting():
	# A batten over a tube 1.2 m long, and the holder at each end of it.
	box('room-steel', (-0.62, 0.030, -0.022), (0.62, 0.062, 0.022), 0.005)
	for end in (-1, 1):
		box('room-dark', (min(end * 0.602, end * 0.622), -0.018, -0.018), (max(end * 0.602, end * 0.622), 0.035, 0.018), 0.005)
	export('tube-fitting')


def pendant():
	# A globe's cap, its cord and what holds that to a ceiling 1.55 m over the globe's middle.
	lathe('room-steel', [(0.0, 0.150), (0.062, 0.150), (0.068, 0.158), (0.064, 0.185), (0.030, 0.205), (0.014, 0.235), (0.0, 0.235)], sides=32)
	rod('room-dark', [(0, 0.23, 0), (0, 1.53, 0)], 0.0045, 8)
	lathe('room-steel', [(0.0, 1.515), (0.045, 1.515), (0.060, 1.525), (0.062, 1.55), (0.0, 1.55)], sides=32)
	export('pendant')


def sofa():
	seats, each = 3, 0.72
	half = seats * each / 2
	box('room-dark', (-half - 0.04, 0.0, -0.36), (half + 0.04, 0.09, 0.34), 0.006)
	box('room-wood', (-half - 0.14, 0.09, -0.44), (half + 0.14, 0.16, 0.42), 0.010, 3)
	box('room-wood', (-half - 0.02, 0.16, -0.44), (half + 0.02, 0.70, -0.40), 0.010, 3)
	for seat in range(seats):
		x = -half + each * (seat + 0.5)
		cushion('room-fabric-blue', (x, 0.300, 0.085), (each - 0.006, 0.28, 0.67), 0.05, 0.022)
		with placed((x, 0.63, -0.305), 0.0, -0.17):
			cushion('room-fabric-blue', (0, 0, 0), (each - 0.01, 0.46, 0.17), 0.06, 0.025)
	for side in (-1, 1):
		cushion('room-fabric-blue', (side * (half + 0.068), 0.375, -0.005), (0.13, 0.43, 0.84), 0.045, 0.006)
	with placed((-half + 0.23, 0.665, -0.06), 0.25, -0.24):
		cushion('room-fabric-rust', (0, 0, 0), (0.42, 0.42, 0.05), 0.0245, 0.055)
	export('sofa')


def armchair():
	# A seat in a shell that goes round it from arm to arm, on a turning foot.
	sections = []
	span = math.radians(232)
	steps = 40
	for step in range(steps + 1):
		share = step / steps
		angle = -math.pi / 2 - span / 2 + span * share
		rise = math.sin(math.pi * share) ** 1.5
		top = 0.60 + 0.20 * rise
		# Its ends are rounded off.
		close = min(1.0, math.sqrt(max(0.0, 1 - (1 - min(share, 1 - share) * steps / 3) ** 2)) if min(share, 1 - share) * steps < 3 else 1.0)
		close = max(close, 0.15)
		low, middle = 0.20, (0.20 + top) / 2
		section = []
		for turn in range(24):
			around = 2 * math.pi * turn / 24
			x, y = math.cos(around), math.sin(around)
			wide = math.copysign(abs(x) ** 0.6, x) * 0.05 * close
			tall = math.copysign(abs(y) ** 0.35, y) * (top - low) / 2 * (0.9 + 0.1 * close)
			radius = 0.365 + wide + 0.05 * rise * max(0.0, (middle + tall - 0.35))
			section.append((radius * math.cos(angle), middle + tall, radius * math.sin(angle)))
		sections.append(section)
	loft('room-fabric-rust', sections)
	edge = [(0.0, 0.24), (0.30, 0.24), (0.318, 0.26), (0.325, 0.30), (0.325, 0.38), (0.315, 0.415), (0.285, 0.437), (0.20, 0.449), (0.0, 0.455)]
	lathe('room-fabric-rust', edge)
	disc('room-dark', 0.30, 0.205, 0.24)
	lathe('room-steel', [(0.0, 0.0), (0.255, 0.0), (0.262, 0.006), (0.255, 0.014), (0.06, 0.03), (0.032, 0.05), (0.030, 0.205), (0.0, 0.205)])
	export('armchair')


def low_table():
	slab('room-wood', rounded((-0.60, -0.34), (0.60, 0.34), 0.10), 1, (0.345, 0.380), 0.008, 3)
	slab('room-dark', rounded((-0.54, -0.28), (0.54, 0.28), 0.07), 1, (0.115, 0.130), 0.004)
	for x in (-0.44, 0.44):
		rod('room-steel', [(x, 0.352, -0.25), (x, 0.0095, -0.27), (x, 0.0095, 0.27), (x, 0.352, 0.25)], 0.0095)
	export('low-table')


def dining_table():
	disc('room-wood', 0.56, 0.705, 0.740, edge=0.012, sides=72)
	disc('room-dark', 0.20, 0.690, 0.706)
	lathe('room-steel', [(0.0, 0.0), (0.30, 0.0), (0.307, 0.007), (0.30, 0.015), (0.09, 0.034), (0.045, 0.07), (0.036, 0.15), (0.036, 0.62),
	                     (0.05, 0.67), (0.10, 0.692), (0.0, 0.692)])
	export('dining-table')


def dining_chair():
	cushion('room-fabric-blue', (0, 0.428, 0.01), (0.44, 0.05, 0.43), 0.024, 0.008)
	slab('room-wood', rounded((-0.215, -0.20), (0.215, 0.22), 0.07), 1, (0.386, 0.405), 0.006)
	for x in (-1, 1):
		rod('room-dark', [(x * 0.175, 0.392, 0.17), (x * 0.215, 0.0, 0.215)], 0.0115)
		rod('room-dark', [(x * 0.215, 0.0, -0.235), (x * 0.180, 0.392, -0.185), (x * 0.183, 0.55, -0.205), (x * 0.185, 0.76, -0.245)], 0.0115)
	# The back, bent to who leans on it.
	sections = []
	for step in range(25):
		share = math.sin(math.pi / 2 * (step / 12 - 1))
		end = max(0.12, (1 - abs(share) ** 4) ** (1 / 3))
		x, z = share * 0.235, -0.250 + 0.045 * share * share
		sections.append([(x, 0.725 + 0.085 * end * math.copysign(abs(math.sin(turn)) ** 0.4, math.sin(turn)),
		                  z + 0.010 * math.copysign(abs(math.cos(turn)) ** 0.7, math.cos(turn)) - 0.12 * (0.085 * math.sin(turn)))
		                 for turn in (2 * math.pi * around / 20 for around in range(20))])
	loft('room-wood', sections)
	export('dining-chair')


def planter():
	# 1.6 m of trough, boarded upright under its rim, with earth in it, crumbs and chips of bark on that.
	outer, inner = rounded((-0.80, -0.20), (0.80, 0.20), 0.03), rounded((-0.765, -0.165), (0.765, 0.165), 0.02)
	box('room-dark', (-0.74, 0.0, -0.15), (0.74, 0.06, 0.15), 0.005)
	ring('room-cream', inner, outer, (0, 0), 1, (0.475, 0.52), 0.007)
	box('room-dark', (-0.775, 0.05, -0.175), (0.775, 0.44, 0.175), 0)
	ring('room-dark', inner, rounded((-0.78, -0.18), (0.78, 0.18), 0.02), (0, 0), 1, (0.42, 0.49), 0)
	for board in range(26):
		x = -0.795 + board * 1.59 / 26
		for side in (-1, 1):
			box('room-wood', (x + 0.003, 0.055, min(side * 0.174, side * 0.194)), (x + 0.058, 0.470, max(side * 0.174, side * 0.194)), 0.004)
	for board in range(6):
		z = -0.174 + board * 0.058
		for side in (-1, 1):
			box('room-wood', (min(side * 0.774, side * 0.794), 0.055, z + 0.0015), (max(side * 0.774, side * 0.794), 0.470, z + 0.0565), 0.004)
	shape = bmesh.new()
	count = (150, 34)
	rough = random.Random(5)

	def high(x, z):
		return 0.455 + 0.010 * math.sin(x * 18 + z * 32) * math.cos(x * 7.6 - z * 25) + 0.004 * math.sin(x * 47 + z * 39) + 0.003 * math.sin(x * 71 - z * 90)

	soil = [[shape.verts.new((x, high(x, z) + rough.gauss(0, 0.0013), z)) for x in (-0.77 + 1.54 * step / count[0] for step in range(count[0] + 1))]
	        for z in (-0.17 + 0.34 * step / count[1] for step in range(count[1] + 1))]
	for z in range(count[1]):
		for x in range(count[0]):
			shape.faces.new((soil[z][x], soil[z + 1][x], soil[z + 1][x + 1], soil[z][x + 1]))
	take('dirt', shape, True)
	for index in range(420):
		chip = index % 3 == 0
		x, z, size = rough.uniform(-0.75, 0.75), rough.uniform(-0.155, 0.155), rough.uniform(0.003, 0.008) * (1.5 if chip else 1)
		shape = bmesh.new()
		bmesh.ops.create_icosphere(shape, subdivisions=1, radius=size)
		turn = Matrix.Rotation(rough.uniform(0, 6.28), 3, 'Y') @ Matrix.Rotation(rough.gauss(0, 0.35), 3, 'X')
		for vertex in shape.verts:
			place = vertex.co * rough.uniform(0.72, 1.2)
			vertex.co = turn @ Vector((place.x * 1.7, place.y * 0.38, place.z * 0.9) if chip else place) + Vector((x, high(x, z) + size * 0.25, z))
		take('pot-fig-bark' if chip else 'dirt', shape, not chip)
	export('planter')


def sideboard():
	# 2.4 m of cupboard against a wall, its back at Z 0, with a bowl and two bottles on it.
	box('room-dark', (-1.14, 0.0, 0.05), (1.14, 0.10, 0.40), 0.005)
	box('room-wood', (-1.20, 0.10, 0.0), (1.20, 0.135, 0.45), 0.006)
	box('room-wood', (-1.20, 0.72, 0.0), (1.20, 0.755, 0.45), 0.006)
	for side in (-1.182, 1.182):
		box('room-wood', (side - 0.018, 0.136, 0.0), (side + 0.018, 0.719, 0.45), 0.004)
	box('room-dark', (-1.16, 0.136, 0.0), (1.16, 0.719, 0.40), 0)
	for door in range(4):
		low = -1.160 + door * 0.58
		box('room-cream', (low + 0.003, 0.140, 0.41), (low + 0.577, 0.715, 0.432), 0.004)
		pull = low + (0.535 if door % 2 == 0 else 0.045)
		rod('room-steel', [(pull, 0.52, 0.43), (pull, 0.52, 0.455), (pull, 0.66, 0.455), (pull, 0.66, 0.43)], 0.0055)
	lathe('room-grey', [(0.0, 0.755), (0.055, 0.755), (0.060, 0.762), (0.12, 0.80), (0.155, 0.835), (0.152, 0.838), (0.115, 0.806), (0.05, 0.772),
	                    (0.0, 0.770)], (-0.72, 0.0, 0.23))
	for x, z, tall, material in ((0.74, 0.20, 0.30, 'room-accent'), (0.90, 0.26, 0.22, 'room-cream')):
		lathe(material, [(0.0, 0.755), (0.045, 0.755), (0.052, 0.762), (0.055, 0.755 + tall * 0.45), (0.045, 0.755 + tall * 0.62), (0.018, 0.755 + tall * 0.78),
		                 (0.016, 0.755 + tall * 0.95), (0.020, 0.755 + tall), (0.012, 0.755 + tall), (0.0, 0.755 + tall * 0.9)], (x, 0.0, z), 32)
	export('sideboard')


def picture():
	# A picture of inlaid plates, 1.5 by 0.9 m about its middle, its back at Z 0: a sun behind three ridges.
	ring('room-dark', [(-0.735, -0.435), (0.735, -0.435), (0.735, 0.435), (-0.735, 0.435)], [(-0.75, -0.45), (0.75, -0.45), (0.75, 0.45), (-0.75, 0.45)],
	     (0, 0), 2, (0.0, 0.040), 0.003)
	box('room-cream', (-0.736, -0.436, 0.004), (0.736, 0.436, 0.012), 0)
	slab('room-accent', circle((0.22, 0.10), 0.20), 2, (0.012, 0.018), 0.002)
	for material, deep, points in (
	        ('room-fabric-blue', 0.022, [(-0.735, -0.02), (-0.45, 0.13), (-0.12, -0.04), (0.18, 0.07), (0.735, -0.10)]),
	        ('room-grey', 0.026, [(-0.735, -0.20), (-0.30, -0.08), (0.10, -0.19), (0.46, -0.03), (0.735, -0.14)]),
	        ('room-frame', 0.030, [(-0.735, -0.27), (-0.55, -0.24), (-0.05, -0.33), (0.40, -0.24), (0.735, -0.31)])):
		slab(material, [(-0.735, -0.435), (0.735, -0.435), *reversed(points)], 2, (0.012, deep), 0.0015)
	export('picture')


def table_things():
	# A tray with two mugs on it, and two books beside.
	slab('room-dark', rounded((-0.19, -0.13), (0.19, 0.13), 0.04), 1, (0.0, 0.006), 0.002)
	ring('room-dark', rounded((-0.18, -0.12), (0.18, 0.12), 0.035), rounded((-0.19, -0.13), (0.19, 0.13), 0.04), (0, 0), 1, (0.0, 0.020), 0.003)
	for x, z, turn in ((-0.07, 0.02, 0.6), (0.075, -0.03, 2.4)):
		with placed((x, 0.006, z), turn):
			lathe('room-cream', [(0.0, 0.0), (0.030, 0.0), (0.036, 0.005), (0.039, 0.05), (0.039, 0.092), (0.0375, 0.094), (0.036, 0.092),
			                     (0.036, 0.05), (0.033, 0.008), (0.0, 0.006)], sides=32)
			rod('room-cream', [(0.037 + 0.026 * math.sin(turn), 0.050 + 0.025 * math.cos(turn), 0)
			                   for turn in (math.pi * step / 10 for step in range(11))], 0.0045, 8)
	with placed((0.36, 0.0, 0.03), 0.3):
		box('room-fabric-blue', (-0.075, 0.0, -0.11), (0.075, 0.022, 0.11), 0.002)
	with placed((0.355, 0.022, 0.035), -0.15):
		box('room-fabric-rust', (-0.065, 0.0, -0.095), (0.065, 0.016, 0.095), 0.002)
	export('table-things')


# The textures.
SIZE = 512
chance = numpy.random.default_rng(133)


def png(asset, word, pixels):
	# A picture of shares from 0 to 1, its rows from the top.
	folder = os.path.join(TEXTURES, asset)
	os.makedirs(folder, exist_ok=True)
	levels = numpy.clip(numpy.rint(pixels * 255), 0, 255).astype(numpy.uint8)

	def chunk(kind, data):
		return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))

	rows = b''.join(b'\0' + row.tobytes() for row in levels)
	with open(os.path.join(folder, f'{asset}-{word}.png'), 'wb') as file:
		file.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', levels.shape[1], levels.shape[0], 8, 2, 0, 0, 0)) +
		           chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def srgb(linear):
	return numpy.where(linear < 0.0031308, linear * 12.92, 1.055 * numpy.maximum(linear, 1e-9) ** (1 / 2.4) - 0.055)


def noise(fall, stretch=1.0, finest=SIZE):
	# Noise that repeats, of a mean of 0 and a spread of 1: how fast it falls with the frequency, how many times longer it is
	# along U than across it, and the most waves across the picture.
	waves = numpy.fft.fftfreq(SIZE, 1 / SIZE)
	far = numpy.hypot(waves[None, :] * stretch, waves[:, None])
	far[0, 0] = 1
	weight = far ** -fall * (far <= finest)
	weight[0, 0] = 0
	made = numpy.fft.ifft2(numpy.fft.fft2(chance.standard_normal((SIZE, SIZE))) * weight).real
	return made / made.std()


def normals(height, metres):
	# Of a height in metres over a repeat of so many: +Y up the picture.
	step = metres / SIZE
	across = (numpy.roll(height, -1, 1) - numpy.roll(height, 1, 1)) / (2 * step)
	up = (numpy.roll(height, 1, 0) - numpy.roll(height, -1, 0)) / (2 * step)
	normal = numpy.stack([-across, -up, numpy.ones_like(height)], -1)
	return normal / numpy.linalg.norm(normal, axis=-1, keepdims=True) * 0.5 + 0.5


def between(dark, light, share):
	share = numpy.clip(share, 0, 1)[..., None]
	return numpy.array(dark) * (1 - share) + numpy.array(light) * share


def make_textures():
	v, u = numpy.mgrid[0:SIZE, 0:SIZE] / SIZE
	# Oak: broad bands and fine lines, both long with the grain, and short dark pores.
	grain = 0.5 + 0.16 * noise(1.6, 14) + 0.10 * noise(0.7, 40)
	pores = numpy.clip(noise(0.3, 30) - 1.6, 0, 1)
	png('wood', 'color', srgb(between((0.115, 0.066, 0.036), (0.34, 0.215, 0.128), grain) * (1 - 0.45 * pores[..., None])))
	# Stone chips in a pale ground, polished.
	count = 900
	places, tones = chance.random((count, 2)), chance.random(count)
	sizes = 0.005 + 0.014 * chance.random(count) ** 2
	stone = between((0.30, 0.285, 0.26), (0.36, 0.345, 0.32), 0.5 + 0.2 * noise(1.0))
	squash = 0.6 + 0.8 * chance.random((count, 2))
	for (x, y), size, tone, (wide, tall) in zip(places, sizes, tones, squash):
		dx, dy = (u - x + 0.5) % 1 - 0.5, (v - y + 0.5) % 1 - 0.5
		turn = tone * 40
		a, b = dx * math.cos(turn) + dy * math.sin(turn), dy * math.cos(turn) - dx * math.sin(turn)
		inside = numpy.clip((size - numpy.maximum(abs(a) * wide + abs(b) * 0.4, abs(b) * tall + abs(a) * 0.3)) * SIZE, 0, 1)[..., None]
		chip = numpy.array(((0.44, 0.42, 0.39), (0.20, 0.195, 0.19), (0.36, 0.30, 0.24), (0.27, 0.28, 0.29))[int(tone * 3.999)])
		stone = stone * (1 - inside) + chip * inside
	png('stone', 'color', srgb(stone))
	# A plain weave, 48 threads to a repeat of a quarter of a metre, over and under by turns.
	threads = 48
	weft, warp = numpy.sin(math.pi * threads * v) ** 2, numpy.sin(math.pi * threads * u) ** 2
	over = (numpy.floor(threads * u) + numpy.floor(threads * v)) % 2
	bend_u, bend_v = numpy.sin(math.pi * ((threads * u) % 1)), numpy.sin(math.pi * ((threads * v) % 1))
	height = numpy.where(over == 0, numpy.sqrt(weft) * (0.45 + 0.55 * bend_u), numpy.sqrt(warp) * (0.45 + 0.55 * bend_v))
	png('fabric', 'normal', normals(height * 0.0009 + 0.00006 * noise(0.5), 0.25))
	melange = 0.80 + 0.09 * noise(0.4) + 0.06 * noise(1.2)
	png('fabric', 'color', srgb(numpy.repeat((melange * (0.55 + 0.45 * height))[..., None], 3, 2)))
	# Cut pile, in tufts.
	tufts = noise(-0.6, 1.0, 150)
	png('carpet', 'normal', normals(tufts * 0.0004, 0.5))
	png('carpet', 'color', srgb(between((0.030, 0.036, 0.044), (0.105, 0.115, 0.125), 0.45 + 0.20 * tufts + 0.10 * noise(1.0))))
	# Studs, five to a repeat of a quarter of a metre, every other row shifted.
	row = numpy.floor(v * 10)
	x, y = (u * 5 + 0.5 * (row % 2)) % 1 - 0.5, (v * 10) % 1 - 0.5
	away = numpy.hypot(x * 0.05, y * 0.025)
	png('rubber', 'normal', normals(0.0012 * numpy.clip((0.0095 - away) / 0.0022, 0, 1) + 0.00002 * noise(0.2), 0.25))
	# What hands and cloths leave on paint and metal: a little more or less of a shine.
	shine = numpy.clip(0.92 + 0.03 * noise(1.5) + 0.012 * noise(0.8), 0, 1)
	png('wear', 'orm', numpy.stack([numpy.ones_like(shine), shine, numpy.ones_like(shine)], -1))


if __name__ == '__main__':
	make_textures()
	bay(False)
	bay(True)
	doorway()
	corridor_end()
	lounge()
	panes()
	panel_fitting('corridor-panel', 1.2, 0.3)
	panel_fitting('lounge-panel', 0.6, 0.6)
	tube_fitting()
	pendant()
	sofa()
	armchair()
	low_table()
	dining_table()
	dining_chair()
	planter()
	sideboard()
	picture()
	table_things()
