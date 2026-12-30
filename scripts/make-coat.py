# Makes the test content's people in a long coat of person.glb, with Blender, headless, no window: person-in-coat.glb, the
# figure as it is, of boxes, and rounded-in-coat.glb, with a body as round as a person's on the same skeleton.
#
#   blender -b --factory-startup --python scripts/make-coat.py
#
# An open-fronted coat to just below the knee, a sleeve on each arm, on the figure's own skeleton and among its clips, marked
# as a garment as an artist would (source/tools/blender/addons/jettison_clothes.py). The same script makes the same files.
import itertools
import math
import os
import sys

import addon_utils
import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Quaternion, Vector

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
ADDON = 'jettison_clothes'
MODELS = os.path.join(ROOT, 'source', 'test', 'content', 'models')
# About the body, and from the collar down: a vertex every four to five centimetres.
COLUMNS, ROW = 36, 0.04
COLLAR, HEM = 1.4, 0.4
# Held above the waist, and looser from there to the hem.
WAIST = 1.0
# Half the coat's width, and its depth before and behind, by height: the figure is a box, so its section is nearly one,
# and stands with its knees 21 cm forward.
SECTIONS = ((1.4, 0.1, 0.09, 0.09), (1.37, 0.172, 0.122, 0.122), (1.2, 0.172, 0.122, 0.125),
            (WAIST, 0.18, 0.135, 0.135), (0.9, 0.19, 0.145, 0.142), (0.7, 0.19, 0.25, 0.15),
            (0.475, 0.21, 0.33, 0.19), (HEM, 0.22, 0.34, 0.21))
SQUARENESS = 6.0
# The gap down the front, as an angle.
OPENING = 0.06
# Where the legs take hold of the skirt, and how much of it they have at the hem.
LEG_TOP, LEG_SHARE = 0.95, 0.6
# How far the hem may go from where the legs take it, in metres.
REACH = 0.6
SLEEVE_SIDES, SLEEVE_ROWS, SLEEVE_RADIUS = 10, 14, 0.066
# The figure's arms hang at its hips, where a coat has to pass: how far out its clips are to hold them, in degrees.
ARMS_OUT = 8
# The rounded body: along each bone, or a share of it, or from one place to another, its radius at either end, how much wider than deep it is
# and how much it swells; and how finely it is made, how near a bone's skin another has a share, and its edge to the arms.
ROUNDED = (
    ('thigh.{}', None, 0.076, 0.056, 1, 0.004), ('shin.{}', None, 0.055, 0.036, 1, 0.01),
    ('foot.{}', ((0, 0.03, 0.04), (0, -0.14, 0.035)), 0.036, 0.032, 1, 0), ('hips', ((0, 0, 0.88), (0, 0, 1)), 0.105, 0.1, 1.35, 0),
    ('chest', ((0, 0, 1.05), (0, 0, 1.27)), 0.09, 0.08, 1.6, 0), ('neck', ((0, 0, 1.35), (0, 0, 1.48)), 0.048, 0.046, 1, 0),
    ('head', ((0, 0, 1.55), (0, 0, 1.59)), 0.085, 0.092, 1, 0))
ROUNDED_ARMS = (
    ('upper-arm.{}', ((0, 0, 1.24), (0, 0.03, 1.04)), 0.052, 0.04, 1, 0.003), ('forearm.{}', None, 0.04, 0.027, 1, 0.004),
    ('hand.{}', 0.35, 0.03, 0.022, 1, 0))
FINE, BLEND = 0.018, 0.012


def smooth(low, high, value):
	share = min(max((value - low) / (high - low), 0.0), 1.0)
	return share * share * (3 - 2 * share)


def section(height):
	for (top, *above), (bottom, *below) in itertools.pairwise(SECTIONS):
		if height >= bottom:
			share = (top - height) / (top - bottom)
			return [a + (b - a) * share for a, b in zip(above, below)]
	return SECTIONS[-1][1:]


def body_part(points, faces, weights, free):
	rows = round((COLLAR - HEM) / ROW) + 1
	for row in range(rows):
		height = COLLAR - row * ROW
		width, before, behind = section(height)
		for column in range(COLUMNS):
			# From the front's one edge round the back to the other; the figure faces -Y.
			angle = -math.pi / 2 + OPENING / 2 + (math.tau - OPENING) * column / (COLUMNS - 1)
			across, along = math.cos(angle), math.sin(angle)
			reach = (abs(across) ** SQUARENESS + abs(along) ** SQUARENESS) ** (-1 / SQUARENESS)
			x, y = across * reach * width, along * reach * (before if along < 0 else behind)
			points.append((x, y, height))
			legs = LEG_SHARE * (1 - smooth(HEM, LEG_TOP, height))
			left = smooth(-0.1, 0.1, x)
			chest = smooth(1.0, 1.1, height)
			weights.append({
			    'chest': chest, 'hips': (1 - chest) * (1 - legs), 'thigh.L': (1 - chest) * legs * left,
			    'thigh.R': (1 - chest) * legs * (1 - left)})
			free.append(1 - smooth(HEM, WAIST, height))
	for row in range(rows - 1):
		for column in range(COLUMNS - 1):
			a, b = row * COLUMNS + column, (row + 1) * COLUMNS + column
			faces.append((a, b, b + 1, a + 1))


def sleeve(rig, side, points, faces, weights, free):
	bones = rig.data.bones
	upper, fore = bones['upper-arm.' + side], bones['forearm.' + side]
	shoulder, elbow, wrist = upper.head_local, upper.tail_local, fore.tail_local
	first = len(points)
	for row in range(SLEEVE_ROWS):
		along = 2 * row / (SLEEVE_ROWS - 1)
		centre = shoulder.lerp(elbow, along) if along < 1 else elbow.lerp(wrist, along - 1)
		axis = ((elbow - shoulder).lerp(wrist - elbow, smooth(0.8, 1.2, along))).normalized()
		right = axis.cross(Vector((0, 1, 0))).normalized()
		ahead = axis.cross(right)
		for step in range(SLEEVE_SIDES):
			angle = math.tau * step / SLEEVE_SIDES
			points.append(tuple(centre + SLEEVE_RADIUS * (math.cos(angle) * right + math.sin(angle) * ahead)))
			lower = smooth(0.8, 1.2, along)
			weights.append({'upper-arm.' + side: 1 - lower, 'forearm.' + side: lower})
			free.append(0.0)
	for row in range(SLEEVE_ROWS - 1):
		for step in range(SLEEVE_SIDES):
			after = (step + 1) % SLEEVE_SIDES
			a, b = first + row * SLEEVE_SIDES, first + (row + 1) * SLEEVE_SIDES
			faces.append((a + step, a + after, b + after, b + step))


def hold_arms_out(rig):
	# Every clip's upper arms, turned out from the shoulder about the way the figure faces.
	for side, way in (('L', -1), ('R', 1)):
		name = f'upper-arm.{side}'
		rest = rig.data.bones[name].matrix_local.to_quaternion()
		turn = rest.inverted() @ Quaternion((0, 1, 0), math.radians(way * ARMS_OUT)) @ rest
		for action in bpy.data.actions:
			curves = {
			    curve.array_index: curve for layer in action.layers for strip in layer.strips for bag in strip.channelbags
			    for curve in bag.fcurves if curve.data_path == f'pose.bones["{name}"].rotation_quaternion'}
			for keys in zip(*(curves[part].keyframe_points for part in range(4)), strict=True):
				held = turn @ Quaternion([key.co.y for key in keys])
				for key, value in zip(keys, held, strict=True):
					key.co.y = value


def rounded_part(rig, shapes):
	# Balls along each bone, made one skin of; and how far each vertex is from each bone's part of it.
	mesh = bmesh.new()
	bars = []
	for name, ends, first, last, flat, swell in shapes:
		for side in 'LR' if '{}' in name else ' ':
			bone = rig.data.bones[name.format(side)]
			aside = Vector((bone.head_local.x, 0, 0))
			start, end = (
			    (aside + Vector(end) for end in ends) if isinstance(ends, tuple) else
			    (bone.head_local, bone.head_local.lerp(bone.tail_local, ends or 1)))
			count = math.ceil((end - start).length / 0.01)
			for step in range(count + 1):
				along = step / count
				radius = first + (last - first) * along + swell * math.sin(math.pi * min(1.4 * along, 1))
				place = Matrix.Translation(start.lerp(end, along)) @ Matrix.Diagonal((flat, 1, 1, 1))
				bmesh.ops.create_icosphere(mesh, subdivisions=2, radius=radius, matrix=place)
			bars.append((bone.name, np.array(start), np.array(end), (first + last) / 2, flat))
	thing = bpy.data.objects.new('Rounded', bpy.data.meshes.new('Rounded'))
	mesh.to_mesh(thing.data)
	mesh.free()
	bpy.context.scene.collection.objects.link(thing)
	remesh = thing.modifiers.new('Skin', 'REMESH')
	remesh.mode, remesh.voxel_size = 'VOXEL', FINE
	smoother = thing.modifiers.new('Smooth', 'SMOOTH')
	smoother.iterations, smoother.factor = 4, 0.5
	made = bpy.data.meshes.new_from_object(thing.evaluated_get(bpy.context.evaluated_depsgraph_get()))
	bpy.data.objects.remove(thing)
	places = np.array([vertex.co for vertex in made.vertices])
	away = []
	for _, start, end, radius, flat in bars:
		way = end - start
		off = places - start - np.clip((places - start) @ way / (way @ way), 0, 1)[:, None] * way
		away.append(np.linalg.norm(off / (flat, 1, 1), axis=1) - radius)
	away = np.stack(away, 1)
	shares = np.exp((away.min(1)[:, None] - away) / BLEND)

	# What is the left's is none of the right's, however near.
	sides = np.array([{'L': 1, 'R': -1}.get(name[-1], 0) if name[-2] == '.' else 0 for name, *_ in bars])
	shares[np.outer(sides[shares.argmax(1)], sides) < 0] = 0
	shares[shares < np.sort(shares, 1)[:, -4][:, None]] = 0
	return made, [name for name, *_ in bars], shares / shares.sum(1)[:, None]


def round_body(rig, person):
	# The figure's body, its arms apart from the rest so that a hand does not grow on to a thigh.
	parts = [rounded_part(rig, shapes) for shapes in (ROUNDED, ROUNDED_ARMS)]
	mesh = bmesh.new()
	for made, *_ in parts:
		mesh.from_mesh(made)
	materials = list(person.data.materials)
	thing = bpy.data.objects.new('Person', bpy.data.meshes.new('Person'))
	mesh.to_mesh(thing.data)
	mesh.free()
	for name in ('person-cloth', 'person-skin'):
		thing.data.materials.append(next(each for each in materials if each.name == name))
	for face in thing.data.polygons:
		face.use_smooth = True
		x, _, z = face.center
		face.material_index = int(z > 1.4 or z < 0.09 or (abs(x) > 0.17 and z < 0.8))
	base = 0
	for made, names, shares in parts:
		for column, name in enumerate(names):
			group = thing.vertex_groups.new(name=name)
			for vertex in np.flatnonzero(shares[:, column] > 0.01):
				group.add([int(base + vertex)], float(shares[vertex, column]), 'REPLACE')
		base += len(made.vertices)
	bpy.context.scene.collection.objects.link(thing)
	thing.parent = rig
	thing.modifiers.new('Rig', 'ARMATURE').object = rig
	bpy.data.objects.remove(person)
	return thing


def dress(model, rounded):
	bpy.ops.wm.read_factory_settings(use_empty=True)
	addon_utils.enable(ADDON, default_set=True)
	clothes = sys.modules[ADDON]
	bpy.ops.import_scene.gltf(filepath=os.path.join(MODELS, 'person.glb'))
	rig = next(thing for thing in bpy.data.objects if thing.type == 'ARMATURE')
	person = next(thing for thing in bpy.data.objects if thing.type == 'MESH' and clothes.rig_of(thing) == rig)
	hold_arms_out(rig)
	if rounded:
		person = round_body(rig, person)

	points, faces, weights, free = [], [], [], []
	body_part(points, faces, weights, free)
	sleeve(rig, 'L', points, faces, weights, free)
	sleeve(rig, 'R', points, faces, weights, free)

	mesh = bpy.data.meshes.new('Coat')
	mesh.from_pydata(points, [], faces)
	for polygon in mesh.polygons:
		polygon.use_smooth = True
	mesh.materials.append(bpy.data.materials.new('coat-wool'))
	coat = bpy.data.objects.new('Coat', mesh)
	bpy.context.scene.collection.objects.link(coat)
	for index, shares in enumerate(weights):
		for name, share in [*shares.items(), (clothes.LOOSE, free[index])]:
			if share > 0:
				group = coat.vertex_groups.get(name) or coat.vertex_groups.new(name=name)
				group.add([index], share, 'REPLACE')
	coat.parent = rig
	coat.modifiers.new('Rig', 'ARMATURE').object = rig
	coat.jettison_garment.worn = True
	coat.jettison_garment.cloth = 'wool'
	coat.jettison_garment.reach = REACH
	print(*clothes.add_rods(coat, person))
	bpy.ops.export_scene.gltf(
	    filepath=os.path.join(MODELS, f'{model}.glb'), export_format='GLB', export_animations=True,
	    export_animation_mode='ACTIONS', export_skins=True, export_extras=True, export_yup=True)


sys.path.insert(0, os.path.join(ROOT, 'source', 'tools', 'blender', 'addons'))
dress('person-in-coat', rounded=False)
dress('rounded-in-coat', rounded=True)
