# Makes the test content's person in a long coat, person-in-coat.glb, of person.glb, with Blender, headless, no window:
#
#   blender -b --factory-startup --python scripts/make-coat.py
#
# An open-fronted coat to just below the knee, a sleeve on each arm, on the figure's own skeleton and among its clips, marked
# as a garment as an artist would (source/tools/blender/addons/jettison_clothes.py). The same script makes the same file.
import itertools
import math
import os
import sys

import addon_utils
import bpy
from mathutils import Vector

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


# The body the coat lies on, as rods: about each bone of the legs, which are square, to their corners; and two across the
# hips, a box taller than one covers.
THIGH, SHIN, HIPS = 0.085, 0.064, 0.13


def stand_body(rig, clothes):
	for side in 'LR':
		for bone, radius in ((f'thigh.{side}', THIGH), (f'shin.{side}', SHIN)):
			ends = rig.data.bones[bone]
			clothes.add_capsule(rig, bone, ends.head_local, ends.tail_local, radius)
	for name, height in (('hips', 0.98), ('hips-low', 0.9)):
		clothes.add_capsule(rig, 'hips', (-0.05, 0, height), (0.05, 0, height), HIPS, name)


def main():
	bpy.ops.wm.read_factory_settings(use_empty=True)
	sys.path.insert(0, os.path.join(ROOT, 'source', 'tools', 'blender', 'addons'))
	addon_utils.enable(ADDON, default_set=True)
	clothes = sys.modules[ADDON]
	bpy.ops.import_scene.gltf(filepath=os.path.join(MODELS, 'person.glb'))
	rig = next(thing for thing in bpy.data.objects if thing.type == 'ARMATURE')
	stand_body(rig, clothes)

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
	bpy.ops.export_scene.gltf(
	    filepath=os.path.join(MODELS, 'person-in-coat.glb'), export_format='GLB', export_animations=True,
	    export_animation_mode='ACTIONS', export_skins=True, export_extras=True, export_yup=True)


main()
