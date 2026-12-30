# Makes the test content's long coat, person-coat.glb, for the figure of person.glb, with Blender, headless, no window:
#
#   blender -b --factory-startup --python scripts/make-coat.py
#
# An open-fronted coat to just below the knee, a sleeve on each arm, on the figure's own skeleton. A vertex's _FREE says how
# loose it is, from 0, held where the bones put it, to 1, hanging (card J204). The same script makes
# the same file.
import itertools
import math
import os

import bpy
from mathutils import Vector

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
MODELS = os.path.join(ROOT, 'source', 'test', 'content', 'models')
# About the body, and from the collar down: a vertex every four to five centimetres.
COLUMNS, ROW = 36, 0.04
COLLAR, HEM = 1.4, 0.4
# Held above the waist, and looser from there to the hem.
WAIST = 1.0
# Half the coat's width, and its depth before and behind, by height: the figure is a box, so its section is nearly one,
# and stands with its knees 21 cm forward.
SECTIONS = ((1.4, 0.1, 0.09, 0.09), (1.37, 0.165, 0.115, 0.115), (1.2, 0.165, 0.115, 0.12),
            (WAIST, 0.16, 0.115, 0.115), (0.9, 0.17, 0.13, 0.125), (0.7, 0.19, 0.25, 0.15),
            (0.475, 0.21, 0.33, 0.19), (HEM, 0.22, 0.34, 0.21))
SQUARENESS = 4.0
# The gap down the front, as an angle.
OPENING = 0.06
# Where the legs take hold of the skirt, and how much of it they have at the hem.
LEG_TOP, LEG_SHARE = 0.95, 0.6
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


def main():
	bpy.ops.wm.read_factory_settings(use_empty=True)
	bpy.ops.import_scene.gltf(filepath=os.path.join(MODELS, 'person.glb'))
	rig = next(thing for thing in bpy.data.objects if thing.type == 'ARMATURE')
	for thing in [thing for thing in bpy.data.objects if thing.type == 'MESH']:
		bpy.data.objects.remove(thing)
	rig.animation_data_clear()
	for action in list(bpy.data.actions):
		bpy.data.actions.remove(action)

	points, faces, weights, free = [], [], [], []
	body_part(points, faces, weights, free)
	sleeve(rig, 'L', points, faces, weights, free)
	sleeve(rig, 'R', points, faces, weights, free)

	mesh = bpy.data.meshes.new('Coat')
	mesh.from_pydata(points, [], faces)
	mesh.attributes.new('_FREE', 'FLOAT', 'POINT').data.foreach_set('value', free)
	for polygon in mesh.polygons:
		polygon.use_smooth = True
	wool = bpy.data.materials.new('coat-wool')
	shader = wool.node_tree.nodes['Principled BSDF']
	shader.inputs['Base Color'].default_value = (0.24, 0.17, 0.11, 1)
	shader.inputs['Roughness'].default_value = 0.9
	mesh.materials.append(wool)
	coat = bpy.data.objects.new('Coat', mesh)
	bpy.context.scene.collection.objects.link(coat)
	for index, shares in enumerate(weights):
		for name, share in shares.items():
			if share > 0:
				group = coat.vertex_groups.get(name) or coat.vertex_groups.new(name=name)
				group.add([index], share, 'REPLACE')
	coat.parent = rig
	coat.modifiers.new('Rig', 'ARMATURE').object = rig
	bpy.ops.export_scene.gltf(
	    filepath=os.path.join(MODELS, 'person-coat.glb'), export_format='GLB', export_animations=False,
	    export_skins=True, export_attributes=True, export_yup=True)


main()
