# Rebuilds the test models in source/test/content/models with Blender, headless, no window:
#
#   blender -b --factory-startup --python scripts/make-test-models.py
#
# crate.glb is a half-metre cargo crate: one mesh node under an empty (a hierarchy, no skin) with
# two materials, the sides' painted with a base-colour texture made here, the frame's a plain
# colour. wok.glb is a wok, which a flame is burnt round as well as drawn (make-particle-sheets.py). arm.glb is a cargo arm
# 1.2 m tall: a lathed column skinned to three bones, with a two-second
# clip, Swing, that turns the base and bends the two upper joints and back. Both sit on the ground at
# the origin, metres, +Y up once exported. walker.glb is a figure's hips and two feet, in place: a
# one-second clip, Walk, and a shorter Run, whose foot contacts and speeds are known (WALK_*, RUN_*),
# the walk's events written as its action's custom property (docs/animation.md, "Clip events"), and
# an Idle and a Sit with no stride; its feet are named foot.L and foot.R, the cook's default.
# person.glb is a whole figure, 1.7 m tall, playing the same clips through legs, and Jump, Fall
# and Land besides (docs/character-moves.md), with arms, a neck, a head and eyes for chains and a look to turn (docs/animation.md, "Feet, hands and gaze"); the ground
# sample's content has a copy. elbow.glb is an arm hanging from its shoulder, 0.7 m up, whose shapes
# elbow-point and biceps its mesh's pose driver weighs by the forearm's bend (docs/characters.md,
# "Correctives driven by the pose"), with a clip, Straight, and another, Bent. lander.glb is the ground
# sample's small vehicle with parts of its own (docs/physics.md, "A vehicle's moving parts"): a hull
# about the origin, four legs that fold into wells under it by a clip, gear, and a hatch in its starboard
# side, by a clip, hatch, each clip from the part stowed to it out; the parts' definition, whose seconds
# are the clips' lengths and whose shapes are the legs, is written beside it. drawn.glb is no model but a
# camera and its clip, a move round the lander with a lens that lengthens, for the ground sample's
# sequence moves (docs/animation.md, "A camera from Blender"). shards.glb is six pieces of a broken
# tile, each a mesh about its own middle, lying face up, for debris (docs/rendering-effects.md,
# "Debris"). Its seed is fixed: the same script makes the same files.
# Cooked, the models draw their library materials (source/test/content/materials), whose textures are
# these images as files of their own (textures/props/crate, textures/characters/arm): a change to an
# image here is written there too, as <material>-color.png.
import math
import os
import random
import shutil
import bpy
from mathutils import Matrix, Vector

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
OUT = os.path.join(ROOT, 'source', 'test', 'content', 'models')
# The ground sample's walker is person.glb, in the sample's own content.
GROUND = os.path.join(ROOT, 'source', 'samples', 'ground', 'assets', 'models')
LANDER_PARTS = os.path.join(GROUND, '..', 'defs', 'parts', 'lander.yaml')
FPS = 24
# The broken tile's pieces: how many, and how far their corners are from their middles at the most, and how thick they are.
SHARDS, SHARD_REACH, SHARD_THICK = 6, 0.05, 0.012


def clear():
	bpy.ops.wm.read_factory_settings(use_empty=True)
	bpy.context.scene.render.fps = FPS


def material(name, width, height, paint):
	# The renderer takes a model's colour from its base-colour texture alone, so every material has
	# one: paint(u, v) is its colour at a texel, with a faint fixed grain over it.
	pixels = []
	for y in range(height):
		for x in range(width):
			grain = ((x * 7 + y * 13) % 17) / 17 * 0.04
			pixels += [min(1.0, k + grain) for k in paint(x / width, y / height)] + [1.0]
	image = bpy.data.images.new(name, width, height)
	image.pixels = pixels
	image.file_format = 'PNG'
	image.pack()
	mat = bpy.data.materials.new(name)
	bsdf = mat.node_tree.nodes['Principled BSDF']
	bsdf.inputs['Roughness'].default_value = 0.7
	node = mat.node_tree.nodes.new('ShaderNodeTexImage')
	node.image = image
	mat.node_tree.links.new(node.outputs['Color'], bsdf.inputs['Base Color'])
	return mat


def crate_sides(u, v):
	# Weathered green plating: a darker border, a diagonal brace and a band of hazard stripes.
	if 0.42 < v < 0.58 and 0.2 < u < 0.8:
		return [0.85, 0.62, 0.08] if int((u + v) * 12) % 2 == 0 else [0.05, 0.05, 0.05]
	if min(u, v, 1 - u, 1 - v) < 0.08 or abs(u - v) < 0.05:
		return [0.10, 0.19, 0.13]
	return [0.16, 0.30, 0.20]


def arm_paint(u, v):
	# Along the column, base (v = 0) to tip: a dark flange and knuckles on orange paint.
	height = v * 1.22
	if height < 0.06 or min(abs(height - 0.4), abs(height - 0.8)) < 0.03 or height > 1.19:
		return [0.12, 0.12, 0.13]
	return [0.80, 0.42, 0.06]


def export(path, apply=True, cameras=False, **options):
	# Applying modifiers leaves a mesh's shape keys out.
	bpy.ops.export_scene.gltf(
	    filepath=os.path.join(OUT, path), export_format='GLB', export_yup=True, export_apply=apply,
	    export_cameras=cameras, export_lights=False, **options)


def make_crate():
	clear()
	root = bpy.data.objects.new('Crate', None)
	bpy.context.scene.collection.objects.link(root)

	# The sides: a cube whose every face shows the whole texture.
	bpy.ops.mesh.primitive_cube_add(size=0.46, location=(0, 0, 0.25))
	body = bpy.context.object
	body.name = 'Body'
	bpy.ops.object.mode_set(mode='EDIT')
	bpy.ops.mesh.select_all(action='SELECT')
	bpy.ops.uv.reset()
	bpy.ops.object.mode_set(mode='OBJECT')
	body.data.materials.append(material('crate-sides', 128, 128, crate_sides))
	body.data.materials.append(material('crate-frame', 16, 16, lambda u, v: [0.55, 0.53, 0.50]))

	# The frame: twelve square bars along the edges, joined into the body as its second material.
	bars = []
	for axis in range(3):
		for a in (-1, 1):
			for b in (-1, 1):
				location = [0.0, 0.0, 0.0]
				others = [i for i in range(3) if i != axis]
				location[others[0]] = a * 0.235
				location[others[1]] = b * 0.235
				location[2] += 0.25
				scale = [0.02, 0.02, 0.02]
				scale[axis] = 0.25
				bpy.ops.mesh.primitive_cube_add(size=2, location=location, scale=scale)
				bars.append(bpy.context.object)
	for bar in bars:
		bar.data.materials.append(body.data.materials[1])
	bpy.ops.object.select_all(action='DESELECT')
	for bar in bars:
		bar.select_set(True)
	body.select_set(True)
	bpy.context.view_layer.objects.active = body
	bpy.ops.object.join()
	for polygon in body.data.polygons:
		polygon.material_index = 0 if polygon.area > 0.05 else 1
	body.parent = root
	export('crate.glb', export_animations=False)


# A wok, open and round-bottomed, its lowest place at the origin: how far its rim is from its middle, how deep it is
# and how thick, and how thick the bead its rim is rolled into, all in metres.
WOK_RIM, WOK_DEPTH, WOK_THICK, WOK_BEAD = 0.33, 0.17, 0.005, 0.008


def make_wok():
	clear()
	round_by = (WOK_RIM ** 2 + WOK_DEPTH ** 2) / (2 * WOK_DEPTH)
	reach = math.asin(WOK_RIM / round_by)
	rises, turns, sides = 24, 8, 96

	def bowl(radius, share):
		return radius * math.sin(reach * share), round_by - radius * math.cos(reach * share)

	# Its profile, (radius, height): up its outside, round the bead and down its inside.
	profile = [bowl(round_by, step / rises) for step in range(rises + 1)]
	for step in range(turns + 1):
		angle = math.pi * (1.2 * step / turns - 0.2)
		profile.append((WOK_RIM + WOK_BEAD * (0.5 + math.cos(angle)), WOK_DEPTH + WOK_BEAD * (0.6 + math.sin(angle))))
	profile += [bowl(round_by - WOK_THICK, step / rises) for step in range(rises, -1, -1)]
	mesh = bpy.data.meshes.new('Wok')
	mesh.from_pydata([(radius * math.cos(angle), radius * math.sin(angle), height)
	                  for angle in (2 * math.pi * side / sides for side in range(sides)) for radius, height in profile], [],
	                 [(side * len(profile) + step, (side + 1) % sides * len(profile) + step,
	                   (side + 1) % sides * len(profile) + step + 1, side * len(profile) + step + 1)
	                  for side in range(sides) for step in range(len(profile) - 1)])
	wok = bpy.data.objects.new('Wok', mesh)
	bpy.context.scene.collection.objects.link(wok)
	bpy.context.view_layer.objects.active = wok
	wok.select_set(True)
	bpy.ops.object.mode_set(mode='EDIT')
	bpy.ops.mesh.select_all(action='SELECT')
	bpy.ops.mesh.remove_doubles(threshold=1.0e-5)
	bpy.ops.mesh.normals_make_consistent(inside=False)
	bpy.ops.object.mode_set(mode='OBJECT')
	bpy.ops.object.shade_smooth()
	mesh.materials.append(bpy.data.materials.new('wok-iron'))
	export('wok.glb', export_animations=False)


def make_arm():
	clear()
	# The column's profile, (height, radius): a flange, the shaft with a knuckle at each joint, a cap.
	profile = [(0.0, 0.18), (0.05, 0.18), (0.06, 0.07)]
	for z in range(1, 23):
		height = 0.06 + z * 0.05
		knuckle = min(abs(height - 0.4), abs(height - 0.8))
		profile.append((height, 0.085 if knuckle < 0.03 else 0.06))
	profile += [(1.2, 0.05), (1.22, 0.0)]
	sides = 16
	vertices, faces = [], []
	for height, radius in profile:
		for s in range(sides):
			angle = 2 * math.pi * s / sides
			vertices.append((radius * math.cos(angle), radius * math.sin(angle), height))
	for ring in range(len(profile) - 1):
		for s in range(sides):
			a, b = ring * sides + s, ring * sides + (s + 1) % sides
			faces.append((a, b, b + sides, a + sides))
	faces.append(tuple(reversed(range(sides))))
	mesh = bpy.data.meshes.new('Arm')
	mesh.from_pydata(vertices, [], faces)
	# The paint varies along the column alone, so every vertex takes the middle of the texture across.
	uvs = mesh.uv_layers.new()
	for loop in mesh.loops:
		uvs.data[loop.index].uv = (0.5, vertices[loop.vertex_index][2] / 1.22)
	mesh.materials.append(material('arm-paint', 32, 128, arm_paint))
	arm = bpy.data.objects.new('Arm', mesh)
	bpy.context.scene.collection.objects.link(arm)

	armature = bpy.data.armatures.new('Rig')
	rig = bpy.data.objects.new('Rig', armature)
	bpy.context.scene.collection.objects.link(rig)
	bpy.context.view_layer.objects.active = rig
	bpy.ops.object.mode_set(mode='EDIT')
	names, parent = ['base', 'lower', 'upper'], None
	for index, name in enumerate(names):
		bone = armature.edit_bones.new(name)
		bone.head = (0, 0, index * 0.4)
		bone.tail = (0, 0, index * 0.4 + 0.4)
		bone.parent = parent
		bone.use_connect = parent is not None
		parent = bone
	bpy.ops.object.mode_set(mode='OBJECT')

	# Each vertex follows the bone its height is in, blended across 10 cm about each joint.
	groups = [arm.vertex_groups.new(name=name) for name in names]
	for vertex in mesh.vertices:
		height = vertex.co.z
		for index, group in enumerate(groups):
			low = 1.0 if index == 0 else min(1.0, max(0.0, (height - (index * 0.4 - 0.05)) / 0.1))
			high = 1.0 if index == 2 else min(1.0, max(0.0, ((index + 1) * 0.4 + 0.05 - height) / 0.1))
			weight = min(low, high)
			if weight > 0.0:
				group.add([vertex.index], weight, 'REPLACE')
	arm.parent = rig
	arm.modifiers.new('Rig', 'ARMATURE').object = rig

	bpy.context.view_layer.objects.active = rig
	bpy.ops.object.mode_set(mode='POSE')
	rig.animation_data_create()
	rig.animation_data.action = bpy.data.actions.new('Swing')
	# (bend, turn) at the clip's extremes: bones lie along their own +Y, so a joint bends about X
	# and the base turns about Y, carrying the bend round with it.
	keys = {'base': (0.0, 0.6), 'lower': (0.5, 0.0), 'upper': (-0.9, 0.0)}
	for frame, sign in ((0, 0.0), (FPS // 2, 1.0), (FPS, 0.0), (FPS * 3 // 2, -1.0), (FPS * 2, 0.0)):
		for name, (bend, turn) in keys.items():
			bone = rig.pose.bones[name]
			bone.rotation_mode = 'XYZ'
			bone.rotation_euler = (bend * sign, turn * sign, 0.0)
			bone.keyframe_insert('rotation_euler', frame=frame)
	bpy.ops.object.mode_set(mode='OBJECT')
	bpy.context.scene.frame_start, bpy.context.scene.frame_end = 0, FPS * 2
	export('arm.glb', export_animations=True, export_animation_mode='ACTIONS', export_skins=True)


# The walk's cycle in frames: each foot is planted for WALK_STANCE frames, sliding back at WALK_SPEED
# metres a second, then swings forward for the rest, rising to WALK_LIFT; the left foot lands at
# WALK_LEFT_LANDS and the right half a cycle later. The cook's tests hold it to these numbers. The run
# is the same gait, shorter, faster and higher (RUN_*), so a blend of the two has feet to keep in step.
WALK_FRAMES = FPS
WALK_STANCE = 14
WALK_SPEED = 1.2
WALK_LIFT = 0.15
WALK_LEFT_LANDS = 3
RUN_FRAMES = 16
RUN_STANCE = 6
RUN_SPEED = 3.5
RUN_LIFT = 0.25
RUN_LEFT_LANDS = 2
JUMP_FRAMES = 8
LAND_FRAMES = 10
ANKLE = 0.05
HIPS = 0.9

# The person's thigh and shin, each this long: a little longer together than from the hips to the
# ankle, so the knee is bent at rest and a stride's end is in reach.
LEG_BONE = 0.475
SHOULDER = 1.3
HEAD = 1.46
EYE = (0.04, -0.075, 1.55)
EYE_RADIUS = 0.028


def foot_at(frame, lands, frames, stance, speed, lift):
	# The foot's (forward, height) at a frame, its ankle's height above the ground.
	phase = (frame - lands) % frames
	reach = speed * stance / FPS / 2
	if phase < stance:
		return reach - 2 * reach * phase / stance, 0.0
	swing = (phase - stance) / (frames - stance)
	return -reach + 2 * reach * swing, lift * math.sin(math.pi * swing)


def key_pose(rig, frame, hips, left, right):
	# Keys the hips' height and each foot's (forward, height) at the frame, in the armature's space.
	# The figure faces -Y, so its left is +X and forward is -Y.
	bone = rig.pose.bones['hips']
	bone.matrix = Matrix.Translation(Vector((0, 0, hips))) @ bone.bone.matrix_local.to_3x3().to_4x4()
	bone.keyframe_insert('location', frame=frame)
	bpy.context.view_layer.update()
	for name, side, (forward, height) in (('foot.L', 1, left), ('foot.R', -1, right)):
		bone = rig.pose.bones[name]
		rest = bone.bone.matrix_local
		bone.matrix = Matrix.Translation(Vector((side * 0.1, -forward, ANKLE + height))) @ rest.to_3x3().to_4x4()
		bone.keyframe_insert('location', frame=frame)
		bpy.context.view_layer.update()


def action(rig, name, frames, key, pose):
	# A clip of frames + 1 keys, pose(frame) giving (hips, left, right) at each, keyed by key.
	clip = bpy.data.actions.new(name)
	rig.animation_data.action = clip
	for frame in range(frames + 1):
		key(rig, frame, *pose(frame))
	return clip


def make_walker():
	clear()
	armature = bpy.data.armatures.new('Rig')
	rig = bpy.data.objects.new('Rig', armature)
	bpy.context.scene.collection.objects.link(rig)
	bpy.context.view_layer.objects.active = rig
	bpy.ops.object.mode_set(mode='EDIT')
	hips = armature.edit_bones.new('hips')
	hips.head, hips.tail = (0, 0, 0.9), (0, 0, 1.0)
	# The figure faces -Y, so its left is +X; each foot bone points forward from the ankle.
	for name, side in (('foot.L', 1), ('foot.R', -1)):
		foot = armature.edit_bones.new(name)
		foot.head, foot.tail = (side * 0.1, 0, ANKLE), (side * 0.1, -0.15, ANKLE)
		foot.parent = hips
	bpy.ops.object.mode_set(mode='OBJECT')

	# A box for the body on the hips and one for each foot, each skinned whole to its bone.
	vertices, faces, groups = [], [], []
	for bone, centre, size in (
	    ('hips', (0, 0, 0.8), (0.3, 0.2, 0.4)), ('foot.L', (0.1, -0.05, 0.05), (0.1, 0.25, 0.1)),
	    ('foot.R', (-0.1, -0.05, 0.05), (0.1, 0.25, 0.1))):
		first = len(vertices)
		for corner in range(8):
			vertices.append(tuple(
			    centre[axis] + (size[axis] / 2 if corner >> axis & 1 else -size[axis] / 2)
			    for axis in range(3)))
		for quad in ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)):
			faces.append(tuple(first + corner for corner in quad))
		groups.append((bone, range(first, first + 8)))
	mesh = bpy.data.meshes.new('Walker')
	mesh.from_pydata(vertices, [], faces)
	body = bpy.data.objects.new('Walker', mesh)
	bpy.context.scene.collection.objects.link(body)
	for bone, indices in groups:
		body.vertex_groups.new(name=bone).add(list(indices), 1.0, 'REPLACE')
	body.parent = rig
	body.modifiers.new('Rig', 'ARMATURE').object = rig

	bpy.context.view_layer.objects.active = rig
	bpy.ops.object.mode_set(mode='POSE')
	rig.animation_data_create()
	add_clips(rig, key_pose)
	bpy.ops.object.mode_set(mode='OBJECT')
	bpy.context.scene.frame_start, bpy.context.scene.frame_end = 0, WALK_FRAMES
	export(
	    'walker.glb', export_animations=True, export_animation_mode='ACTIONS', export_skins=True,
	    export_extras=True)


def add_clips(rig, key):
	walk = action(rig, 'Walk', WALK_FRAMES, key, lambda frame: (
	    HIPS, foot_at(frame, WALK_LEFT_LANDS, WALK_FRAMES, WALK_STANCE, WALK_SPEED, WALK_LIFT),
	    foot_at(frame, WALK_LEFT_LANDS + WALK_FRAMES // 2, WALK_FRAMES, WALK_STANCE, WALK_SPEED, WALK_LIFT)))
	# Events in seconds of the exported clip, frame / FPS: the cycle's start, and a tag held over
	# the middle half of the stride, which a control file reads.
	walk['events'] = {'cycle': [0.0], 'hold:body.stride': [0.25], 'release:body.stride': [0.75]}
	run = action(rig, 'Run', RUN_FRAMES, key, lambda frame: (
	    HIPS - 0.05, foot_at(frame, RUN_LEFT_LANDS, RUN_FRAMES, RUN_STANCE, RUN_SPEED, RUN_LIFT),
	    foot_at(frame, RUN_LEFT_LANDS + RUN_FRAMES // 2, RUN_FRAMES, RUN_STANCE, RUN_SPEED, RUN_LIFT)))
	# The run's own event, a quarter second in, which a blend hears only while the run leads it.
	run['events'] = {'push': [0.25]}
	# Standing, the hips rising and falling a centimetre over two seconds, the feet still: no stride.
	action(rig, 'Idle', 2 * FPS, key, lambda frame: (
	    HIPS - 0.01 * math.sin(math.pi * frame / FPS), (0.0, 0.0), (0.0, 0.0)))
	# Seated on what the figure is given to sit on: the hips at a chair's height, the feet before them.
	action(rig, 'Sit', FPS, key, lambda frame: (0.45, (0.3, 0.0), (0.3, 0.0)))
	rig.animation_data.action = walk


def add_jump_clips(rig, key):
	# In the air each foot keeps its height within the clip, so the cook takes none for a step.
	walk = rig.animation_data.action
	action(rig, 'Jump', JUMP_FRAMES, key, lambda frame: (
	    HIPS + 0.02, (0.05 + 0.2 * frame / JUMP_FRAMES, 0.22), (0.05 - 0.25 * frame / JUMP_FRAMES, 0.1)))
	action(rig, 'Fall', FPS, key, lambda frame: (
	    HIPS + 0.02, (0.16 + 0.03 * math.sin(math.tau * frame / FPS), 0.1),
	    (-0.12 - 0.03 * math.sin(math.tau * frame / FPS), 0.06)))
	# The hips dropped over the feet and raised again, both feet heard as it starts.
	land = action(rig, 'Land', LAND_FRAMES, key, lambda frame: (
	    HIPS - 0.28 * math.sin(math.pi * (frame + 1) / (LAND_FRAMES + 1)), (0.08, 0.0), (-0.04, 0.0)))
	land['events'] = {'foot.left': [0.0], 'foot.right': [0.0]}
	rig.animation_data.action = walk


def knee_between(hip, ankle):
	# Where the knee is, forward (-Y) of the line from the hip to the ankle, in the plane across X.
	along = ankle - hip
	forward = Vector((0, along.z, -along.y)).normalized()
	return hip + along / 2 + forward * math.sqrt(LEG_BONE ** 2 - along.length_squared / 4)


def key_person(rig, frame, hips, left, right):
	# As key_pose, each foot reached through its thigh and shin.
	def turn(name, head, direction):
		# The bone at head, turned from rest so it points along direction.
		bone = rig.pose.bones[name]
		rest = bone.bone.matrix_local.to_3x3()
		bone.matrix = Matrix.Translation(head) @ (
		    rest.col[1].rotation_difference(direction).to_matrix() @ rest).to_4x4()
		bone.keyframe_insert('rotation_quaternion', frame=frame)
		bpy.context.view_layer.update()

	bone = rig.pose.bones['hips']
	bone.matrix = Matrix.Translation(Vector((0, 0, hips))) @ bone.bone.matrix_local.to_3x3().to_4x4()
	bone.keyframe_insert('location', frame=frame)
	bpy.context.view_layer.update()
	for side, x, (forward, height) in (('L', 0.1, left), ('R', -0.1, right)):
		hip, ankle = Vector((x, 0, hips)), Vector((x, -forward, ANKLE + height))
		knee = knee_between(hip, ankle)
		turn('thigh.' + side, hip, knee - hip)
		turn('shin.' + side, knee, ankle - knee)
		turn('foot.' + side, ankle, Vector((0, -1, 0)))


def make_person():
	clear()
	armature = bpy.data.armatures.new('Rig')
	rig = bpy.data.objects.new('Rig', armature)
	bpy.context.scene.collection.objects.link(rig)
	bpy.context.view_layer.objects.active = rig
	bpy.ops.object.mode_set(mode='EDIT')

	# Each bone's name, its parent's, its head and its tail. The figure faces -Y, so its left is +X.
	bones = [
	    ('hips', None, (0, 0, HIPS), (0, 0, 1.0)), ('chest', 'hips', (0, 0, 1.0), (0, 0, 1.3)),
	    ('neck', 'chest', (0, 0, 1.38), (0, 0, HEAD)), ('head', 'neck', (0, 0, HEAD), (0, 0, 1.68))]
	for side, x in (('L', 1), ('R', -1)):
		hip, ankle = Vector((x * 0.1, 0, HIPS)), Vector((x * 0.1, 0, ANKLE))
		knee = knee_between(hip, ankle)
		shoulder, elbow = (x * 0.19, 0, SHOULDER), (x * 0.21, 0.03, 1.04)
		wrist = (x * 0.21, -0.02, 0.79)
		eye = (x * EYE[0], EYE[1], EYE[2])
		bones += [
		    ('thigh.' + side, 'hips', hip, knee), ('shin.' + side, 'thigh.' + side, knee, ankle),
		    ('foot.' + side, 'shin.' + side, ankle, ankle + Vector((0, -0.15, 0))),
		    ('upper-arm.' + side, 'chest', shoulder, elbow),
		    ('forearm.' + side, 'upper-arm.' + side, elbow, wrist),
		    ('hand.' + side, 'forearm.' + side, wrist, (x * 0.21, -0.03, 0.69)),
		    ('eye.' + side, 'head', eye, (eye[0], eye[1] - EYE_RADIUS, eye[2]))]
	for name, parent, head, tail in bones:
		bone = armature.edit_bones.new(name)
		bone.head, bone.tail = head, tail
		if parent is not None:
			bone.parent = armature.edit_bones[parent]
	bpy.ops.object.mode_set(mode='OBJECT')

	# A box along each limb's bone and about each other part, and a ball for each eye with its front a
	# pupil, each skinned whole to its bone; the materials are its own.
	vertices, faces, groups, materials = [], [], [], []

	def add(bone, points, polygons, slots):
		first = len(vertices)
		vertices.extend(tuple(point) for point in points)
		faces.extend(tuple(first + corner for corner in polygon) for polygon in polygons)
		materials.extend(slots)
		groups.append((bone, range(first, first + len(points))))

	def box(bone, slot, size, place):
		corners = [place @ Vector(
		    [size[axis] / 2 if corner >> axis & 1 else -size[axis] / 2 for axis in range(3)])
		    for corner in range(8)]
		quads = ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5))
		add(bone, corners, quads, [slot] * 6)

	cloth, skin, white, pupil = range(4)
	box('hips', cloth, (0.28, 0.18, 0.16), Matrix.Translation((0, 0, 0.94)))
	box('chest', cloth, (0.3, 0.19, 0.34), Matrix.Translation((0, 0, 1.2)))
	box('neck', skin, (0.09, 0.09, 0.12), Matrix.Translation((0, 0, 1.41)))
	box('head', skin, (0.17, 0.17, 0.24), Matrix.Translation((0, 0, 1.57)))
	widths = {'thigh': (cloth, 0.12), 'shin': (cloth, 0.09), 'upper-arm': (cloth, 0.08),
	          'forearm': (skin, 0.065), 'hand': (skin, 0.07)}
	for name, _, head, tail in bones:
		part, _, side = name.partition('.')
		head, along = Vector(head), Vector(tail) - Vector(head)
		if part in widths:
			slot, width = widths[part]
			place = Matrix.Translation(head + along / 2) @ along.to_track_quat('Z', 'Y').to_matrix().to_4x4()
			box(name, slot, (width, width, along.length), place)
		elif part == 'foot':
			box(name, skin, (0.09, 0.25, 0.09), Matrix.Translation(head + Vector((0, -0.05, -0.005))))
		elif part == 'eye':
			rings, sides = 8, 12
			points = [head + EYE_RADIUS * Vector((
			    math.sin(math.pi * ring / rings) * math.cos(math.tau * step / sides),
			    -math.cos(math.pi * ring / rings),
			    math.sin(math.pi * ring / rings) * math.sin(math.tau * step / sides)))
			    for ring in range(rings + 1) for step in range(sides)]
			quads, slots = [], []
			for ring in range(rings):
				for step in range(sides):
					after = (step + 1) % sides
					quad = [ring * sides + step, ring * sides + after,
					        (ring + 1) * sides + after, (ring + 1) * sides + step]
					quads.append(quad)
					slots.append(pupil if ring < 2 else white)
			add(name, points, quads, slots)

	mesh = bpy.data.meshes.new('Person')
	mesh.from_pydata(vertices, [], faces)
	for polygon, slot in zip(mesh.polygons, materials):
		polygon.material_index = slot
	for name, colour, roughness in (
	    ('person-cloth', (0.22, 0.32, 0.5, 1), 0.7), ('person-skin', (0.78, 0.58, 0.46, 1), 0.6),
	    ('person-eye', (0.9, 0.9, 0.88, 1), 0.3), ('person-pupil', (0.02, 0.02, 0.03, 1), 0.3)):
		mat = bpy.data.materials.new(name)
		bsdf = mat.node_tree.nodes['Principled BSDF']
		bsdf.inputs['Base Color'].default_value = colour
		bsdf.inputs['Roughness'].default_value = roughness
		mesh.materials.append(mat)
	mesh.validate()
	body = bpy.data.objects.new('Person', mesh)
	bpy.context.scene.collection.objects.link(body)
	for bone, indices in groups:
		body.vertex_groups.new(name=bone).add(list(indices), 1.0, 'REPLACE')
	bpy.context.view_layer.objects.active = body
	bpy.ops.object.mode_set(mode='EDIT')
	bpy.ops.mesh.select_all(action='SELECT')
	bpy.ops.mesh.remove_doubles(threshold=1e-6)
	bpy.ops.mesh.normals_make_consistent(inside=False)
	bpy.ops.object.mode_set(mode='OBJECT')
	body.parent = rig
	body.modifiers.new('Rig', 'ARMATURE').object = rig

	bpy.context.view_layer.objects.active = rig
	bpy.ops.object.mode_set(mode='POSE')
	rig.animation_data_create()
	add_clips(rig, key_person)
	add_jump_clips(rig, key_person)
	bpy.ops.object.mode_set(mode='OBJECT')
	bpy.context.scene.frame_start, bpy.context.scene.frame_end = 0, WALK_FRAMES
	export(
	    'person.glb', export_animations=True, export_animation_mode='ACTIONS', export_skins=True,
	    export_extras=True)
	os.makedirs(GROUND, exist_ok=True)
	shutil.copyfile(os.path.join(OUT, 'person.glb'), os.path.join(GROUND, 'person.glb'))



# The elbow's arm, down from the shoulder: the heights of its joints and its fingertips, and how far the
# skin blends about each.
SHOULDER_HEIGHT = 0.7
ELBOW_HEIGHT = 0.4
WRIST_HEIGHT = 0.14
TIP_HEIGHT = 0.02
SKIN_BLEND = 0.05

# The forearm's bend, in degrees, towards +X, as the clip Bent has it, and the driver's poses: at each
# bend, the shapes' weights.
ELBOW_BENT = 130
ELBOW_POSES = {
    0: {}, 65: {'elbow-point': 0.45, 'biceps': 0.6}, 130: {'elbow-point': 1.0, 'biceps': 1.0}}


def make_elbow():
	clear()
	# (height, radius) from the shoulder down: the upper arm, the elbow, the forearm, the wrist, a mitt.
	profile = [
	    (0.70, 0.0), (0.695, 0.035), (0.68, 0.052), (0.55, 0.05), (0.40, 0.042), (0.33, 0.045), (0.16, 0.028),
	    (0.12, 0.03), (0.07, 0.036), (0.03, 0.022), (0.02, 0.0)]
	heights = [0.70, 0.695] + [0.69 - 0.01 * ring for ring in range(66)] + [0.03, 0.025, 0.02]
	sides = 32

	def radius(height):
		for (above, wide), (below, narrow) in zip(profile, profile[1:]):
			if height >= below:
				return narrow + (wide - narrow) * (height - below) / (above - below)
		return 0.0

	vertices, faces = [], []
	for height in heights:
		for s in range(sides):
			angle = 2 * math.pi * s / sides
			vertices.append((radius(height) * math.cos(angle), radius(height) * math.sin(angle), height))
	for ring in range(len(heights) - 1):
		for s in range(sides):
			a, b = ring * sides + s, ring * sides + (s + 1) % sides
			faces.append((a, a + sides, b + sides, b))
	mesh = bpy.data.meshes.new('Elbow')
	mesh.from_pydata(vertices, [], faces)
	mat = bpy.data.materials.new('person-skin')
	mat.node_tree.nodes['Principled BSDF'].inputs['Base Color'].default_value = (0.78, 0.58, 0.46, 1)
	mesh.materials.append(mat)
	arm = bpy.data.objects.new('Elbow', mesh)
	bpy.context.scene.collection.objects.link(arm)
	bpy.context.view_layer.objects.active = arm
	bpy.ops.object.mode_set(mode='EDIT')
	bpy.ops.mesh.select_all(action='SELECT')
	bpy.ops.mesh.remove_doubles(threshold=1e-6)
	bpy.ops.mesh.normals_make_consistent(inside=False)
	bpy.ops.object.mode_set(mode='OBJECT')
	for polygon in mesh.polygons:
		polygon.use_smooth = True

	# The shapes, on the arm at rest: the back of the elbow, which the skinning folds in, pushed out, by
	# more than it is seen to move as the blend of two bones shortens it; and the biceps swollen.
	arm.shape_key_add(name='Basis')
	for name, height, spread, side, out in (
	    ('elbow-point', ELBOW_HEIGHT, 0.035, -1, 0.075), ('biceps', 0.55, 0.055, 1, 0.035)):
		key = arm.shape_key_add(name=name)
		key.value = 0.0
		for vertex in mesh.vertices:
			x, y, z = vertex.co
			facing = max(0.0, side * x / max(math.hypot(x, y), 1e-6))
			key.data[vertex.index].co.x = x + side * out * facing * math.exp(-((z - height) / spread) ** 2)

	armature = bpy.data.armatures.new('Rig')
	rig = bpy.data.objects.new('Rig', armature)
	bpy.context.scene.collection.objects.link(rig)
	bpy.context.view_layer.objects.active = rig
	bpy.ops.object.mode_set(mode='EDIT')
	joints = [('upper-arm', SHOULDER_HEIGHT), ('forearm', ELBOW_HEIGHT), ('hand', WRIST_HEIGHT), (None, TIP_HEIGHT)]
	parent = None
	for (name, head), (_, tail) in zip(joints, joints[1:]):
		bone = armature.edit_bones.new(name)
		bone.head, bone.tail, bone.parent = (0, 0, head), (0, 0, tail), parent
		parent = bone
	bpy.ops.object.mode_set(mode='OBJECT')
	groups = [arm.vertex_groups.new(name=name) for name, _ in joints[:-1]]
	for vertex in mesh.vertices:
		# How far down the arm each joint's bone has taken over from the one above it.
		taken = [1.0] + [
		    min(1.0, max(0.0, (joint + SKIN_BLEND - vertex.co.z) / (2 * SKIN_BLEND)))
		    for joint in (ELBOW_HEIGHT, WRIST_HEIGHT)] + [0.0]
		for index, group in enumerate(groups):
			if taken[index] > taken[index + 1]:
				group.add([vertex.index], taken[index] - taken[index + 1], 'REPLACE')
	arm.parent = rig
	arm.modifiers.new('Rig', 'ARMATURE').object = rig

	# The forearm turned about the armature's Y, from its rest and in its rest's axes, as a pose bone has it
	# and as the driver takes it.
	rest = armature.bones['forearm'].matrix_local.to_3x3()

	def bend(degrees):
		return (rest.inverted() @ Matrix.Rotation(math.radians(-degrees), 3, 'Y') @ rest).to_quaternion()

	mesh['poseDrivers'] = [{
	    'joint': 'forearm',
	    'measure': 'swing',
	    'poses': [
	        {'rotation': [turn.x, turn.y, turn.z, turn.w], 'shapes': shapes}
	        for turn, shapes in ((bend(degrees), shapes) for degrees, shapes in ELBOW_POSES.items())]}]

	bpy.ops.object.mode_set(mode='POSE')
	rig.animation_data_create()

	def key_bend(rig, frame, degrees):
		bone = rig.pose.bones['forearm']
		bone.rotation_quaternion = bend(degrees)
		bone.keyframe_insert('rotation_quaternion', frame=frame)

	action(rig, 'Straight', FPS, key_bend, lambda frame: (0,))
	action(rig, 'Bent', FPS, key_bend, lambda frame: (ELBOW_BENT,))
	bpy.ops.object.mode_set(mode='OBJECT')
	bpy.context.scene.frame_start, bpy.context.scene.frame_end = 0, FPS
	export(
	    'elbow.glb', apply=False, export_animations=True, export_animation_mode='ACTIONS', export_skins=True,
	    export_extras=True)


# The lander: half its hull's sides (src/Ground.h of the ground sample, kLanderHalfExtents), its nose along +Y;
# each leg's hinge, out from the middle, along and up, how long the leg is from it to its ankle and how
# thick, and half its pad's side and the pad's thickness.
LANDER = (1.5, 2.0, 0.6)
HINGE = (0.9, 1.35, -0.45)
LEG = 0.87
LEG_THICK = 0.14
PAD = 0.2
PAD_THICK = 0.08
# The hatch: half its width, its sill, its top and its thickness, and how far it swings down, in degrees.
HATCH = (0.49, -0.21, 0.37, 0.06)
HATCH_SWING = 110
# Each clip's length in frames; the rear legs start this many after the front ones and end as many later.
GEAR_FRAMES = 3 * FPS
GEAR_LAG = FPS // 2
HATCH_FRAMES = FPS * 3 // 2


def make_lander():
	clear()
	colours = {
	    'lander-hull': ((0.72, 0.72, 0.7, 1), 0.5), 'lander-dark': ((0.04, 0.045, 0.055, 1), 0.35),
	    'lander-gear': ((0.3, 0.32, 0.36, 1), 0.4), 'lander-hatch': ((0.8, 0.36, 0.07, 1), 0.5)}
	for name, (colour, roughness) in colours.items():
		bsdf = bpy.data.materials.new(name).node_tree.nodes['Principled BSDF']
		bsdf.inputs['Base Color'].default_value = colour
		bsdf.inputs['Roughness'].default_value = roughness

	def solid(name, slots, vertices, faces, materials=None):
		mesh = bpy.data.meshes.new(name)
		mesh.from_pydata(vertices, [], faces)
		for slot in slots:
			mesh.materials.append(bpy.data.materials[slot])
		for polygon, slot in zip(mesh.polygons, materials or [0] * len(faces)):
			polygon.material_index = slot
		mesh.validate()
		thing = bpy.data.objects.new(name, mesh)
		bpy.context.scene.collection.objects.link(thing)
		return thing

	def boxes(name, slot, bounds):
		# Boxes from a low corner to a high one, as one mesh.
		vertices, faces = [], []
		for low, high in bounds:
			first = len(vertices)
			vertices += [tuple((high if corner >> axis & 1 else low)[axis] for axis in range(3)) for corner in range(8)]
			faces += [tuple(first + corner for corner in quad) for quad in (
			    (0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5))]
		return solid(name, [slot], vertices, faces)

	# The hull: eight-sided sections from the tail to the nose, each (along, half its width, bottom, top),
	# its corners cut by CUT. The slope behind the nose is the windscreen.
	cut = 0.2
	sections = [(-LANDER[1], 1.25, -0.5, 0.45), (-1.75, LANDER[0], -LANDER[2], LANDER[2]),
	            (1.0, LANDER[0], -LANDER[2], LANDER[2]), (1.65, 1.3, -0.6, 0.2), (LANDER[1], 0.9, -0.45, -0.02)]
	ring = [(1, 0, 1), (1, 1, 0), (1, 1, 0), (1, 0, 1), (-1, 0, 1), (-1, 1, 0), (-1, 1, 0), (-1, 0, 1)]
	vertices, faces, materials = [], [], []
	for along, wide, low, high in sections:
		for corner, (side, flank, _) in enumerate(ring):
			up = corner in (2, 3, 4, 5)
			taken = min(cut, (high - low) / 3)
			height = (high - (taken if flank else 0)) if up else (low + (taken if flank else 0))
			vertices.append((side * (wide if flank else wide - cut), along, height))
	for section in range(len(sections) - 1):
		for corner in range(8):
			after = (corner + 1) % 8
			faces.append((section * 8 + corner, section * 8 + 8 + corner, section * 8 + 8 + after, section * 8 + after))
			materials.append(1 if section == 2 and corner == 3 else 0)
	faces += [tuple(range(8)), tuple(reversed(range(len(vertices) - 8, len(vertices))))]
	hull = solid('hull', ['lander-hull', 'lander-dark'], vertices, faces, materials + [0, 0])

	# The wells the legs fold into and the room behind the hatch, cut out of it, dark within.
	wide, sill, head, thick = HATCH
	wells = [((x * HINGE[0] - 0.24, min(y * 0.2, y * 1.52), -1.0), (x * HINGE[0] + 0.24, max(y * 0.2, y * 1.52), -0.3))
	         for x in (-1, 1) for y in (-1, 1)]
	cutter = boxes('cutter', 'lander-dark', wells + [((0.75, -wide - 0.01, sill - 0.01), (2.0, wide + 0.01, head + 0.01))])
	cut_out = hull.modifiers.new('wells', 'BOOLEAN')
	cut_out.object, cut_out.operation, cut_out.solver = cutter, 'DIFFERENCE', 'EXACT'
	cut_out.material_mode = 'TRANSFER'
	bpy.context.view_layer.objects.active = hull
	hull.select_set(True)
	bpy.ops.object.modifier_apply(modifier='wells')
	bpy.data.objects.remove(cutter)

	armature = bpy.data.armatures.new('Rig')
	rig = bpy.data.objects.new('Rig', armature)
	bpy.context.scene.collection.objects.link(rig)
	bpy.context.view_layer.objects.active = rig
	bpy.ops.object.mode_set(mode='EDIT')
	legs = [(end + side, x, y) for end, y in (('front-', 1), ('rear-', -1)) for side, x in (('starboard', 1), ('port', -1))]
	for name, x, y in legs:
		leg = armature.edit_bones.new('leg-' + name)
		leg.head = (x * HINGE[0], y * HINGE[1], HINGE[2])
		leg.tail = (x * HINGE[0], y * (HINGE[1] - LEG), HINGE[2])
		pad = armature.edit_bones.new('pad-' + name)
		pad.head, pad.tail, pad.parent = leg.tail, leg.tail - Vector((0, y * PAD, 0)), leg
	bone = armature.edit_bones.new('hatch')
	bone.head, bone.tail = (LANDER[0], 0, sill), (LANDER[0], 0, head)
	bpy.ops.object.mode_set(mode='OBJECT')

	# Each part a mesh of its own on its bone, unskinned, in its place with every part stowed, and named
	# apart from the bone.
	def carry(thing, bone=None):
		thing.parent = rig
		if bone is not None:
			thing.parent_type, thing.parent_bone = 'BONE', bone
		bpy.context.view_layer.update()
		thing.matrix_world = Matrix.Identity(4)

	carry(hull)
	for name, x, y in legs:
		along, half = y * (HINGE[1] - LEG), LEG_THICK / 2
		across = x * HINGE[0]
		carry(boxes(f'leg-{name}-mesh', 'lander-gear', [
		    ((across - half, min(along, y * (HINGE[1] + half)), HINGE[2] - half), (across + half, max(along, y * (HINGE[1] + half)), HINGE[2] + half)),
		    ((across - 0.13, y * HINGE[1] - 0.1, HINGE[2] - 0.1), (across + 0.13, y * HINGE[1] + 0.1, HINGE[2] + 0.1))]), 'leg-' + name)
		carry(boxes(f'pad-{name}-mesh', 'lander-gear', [
		    ((across - PAD, along - PAD, HINGE[2] - PAD_THICK), (across + PAD, along + PAD, HINGE[2]))]), 'pad-' + name)
	carry(boxes('hatch-mesh', 'lander-hatch', [((LANDER[0] - thick, -wide, sill), (LANDER[0], wide, head))]), 'hatch')

	bpy.context.view_layer.objects.active = rig
	bpy.ops.object.mode_set(mode='POSE')
	rig.animation_data_create()

	def turn(name, degrees, axis, frame):
		# The bone turned about an axis of the model's, from its rest.
		bone = rig.pose.bones[name]
		rest = bone.bone.matrix_local.to_3x3()
		bone.rotation_quaternion = (rest.inverted() @ Matrix.Rotation(math.radians(degrees), 3, axis) @ rest).to_quaternion()
		bone.keyframe_insert('rotation_quaternion', frame=frame)

	def eased(share):
		share = min(1.0, max(0.0, share))
		return share * share * (3 - 2 * share)

	def key_gear(rig, frame, front, rear):
		# A leg swings down from along the hull; its pad turns back by as much, so it stays level.
		for name, _, y in legs:
			swing = y * 90 * (front if y > 0 else rear)
			turn('leg-' + name, swing, 'X', frame)
			turn('pad-' + name, -swing, 'X', frame)

	moving = GEAR_FRAMES - GEAR_LAG
	action(rig, 'gear', GEAR_FRAMES, key_gear, lambda frame: (
	    eased(frame / moving), eased((frame - GEAR_LAG) / moving)))
	action(rig, 'hatch', HATCH_FRAMES, lambda rig, frame, open: turn('hatch', HATCH_SWING * open, 'Y', frame),
	       lambda frame: (eased(frame / HATCH_FRAMES),))
	bpy.ops.object.mode_set(mode='OBJECT')
	bpy.context.scene.frame_start, bpy.context.scene.frame_end = 0, GEAR_FRAMES
	# Each clip moves its own part's bones alone, so the gear's does not hold the hatch.
	export(
	    os.path.join(GROUND, 'lander.glb'), export_animations=True, export_animation_mode='ACTIONS',
	    export_optimize_animation_size=True, export_optimize_animation_keep_anim_armature=False)

	# The legs as they stand, a box each, in the engine's axes (its Y is up, its Z Blender's -Y).
	top, sole = HINGE[2], HINGE[2] - LEG - PAD_THICK
	os.makedirs(os.path.dirname(LANDER_PARTS), exist_ok=True)
	with open(LANDER_PARTS, 'w') as f:
		f.write("# Written by scripts/make-test-models.py with the lander's model: its parts, each taking its clip's length,\n"
		        '# and its legs as the gear holds them out.\n'
		        'version: 1\nshape: lander\nparts:\n'
		        f'  - name: gear\n    seconds: {GEAR_FRAMES / FPS:g}\n    shapes:\n')
		for _, x, y in legs:
			f.write(f'      - {{offset: [{x * HINGE[0]:g}, {(top + sole) / 2:g}, {-y * HINGE[1]:g}], '
			        f'halfExtents: [{PAD:g}, {(top - sole) / 2:g}, {PAD:g}]}}\n')
		f.write(f'  - name: hatch\n    seconds: {HATCH_FRAMES / FPS:g}\n')


# The drawn camera's move, in Blender's axes about the lander's pad: seconds, where it is, and its lens in
# millimetres; it looks at DRAWN_AT throughout.
DRAWN = ((0, (7, 5, 1.2), 35), (2, (8, -1, 2.6), 35), (4, (4, -6, 1.6), 70))
DRAWN_AT = (0, 0, 1.6)


def make_drawn_camera():
	clear()
	lens = bpy.data.cameras.new('Camera')
	camera = bpy.data.objects.new('Camera', lens)
	bpy.context.scene.collection.objects.link(camera)
	camera.rotation_mode = 'QUATERNION'
	for seconds, place, length in DRAWN:
		camera.location = place
		camera.rotation_quaternion = (Vector(DRAWN_AT) - Vector(place)).to_track_quat('-Z', 'Y')
		lens.lens = length
		for thing, value in ((camera, 'location'), (camera, 'rotation_quaternion'), (lens, 'lens')):
			thing.keyframe_insert(value, frame=seconds * FPS)
	bpy.context.scene.frame_start, bpy.context.scene.frame_end = 0, DRAWN[-1][0] * FPS
	# The lens is no node's: it is written as KHR_animation_pointer's, which the exporter leaves off.
	export(
	    os.path.join(GROUND, '..', 'cinematics', 'drawn.glb'), cameras=True, export_animations=True,
	    export_animation_mode='ACTIONS', export_pointer_animation=True)


def make_shards():
	clear()
	chance = random.Random(145)
	for shard in range(SHARDS):
		corners = chance.randint(4, 6)
		turns = [(corner + chance.uniform(-0.3, 0.3)) / corners * 2 * math.pi for corner in range(corners)]
		outline = [Vector((math.cos(turn), math.sin(turn))) * SHARD_REACH * chance.uniform(0.55, 1.0) for turn in turns]
		middle = sum(outline, Vector((0.0, 0.0))) / corners

		# The glazed face, the back, and between them the break, which slants.
		face = [corner - middle for corner in outline]
		back = [corner * chance.uniform(0.86, 1.06) for corner in face]
		mesh = bpy.data.meshes.new(f'Shard.{shard + 1}')
		mesh.from_pydata(
		    [(*corner, SHARD_THICK / 2) for corner in face] + [(*corner, -SHARD_THICK / 2) for corner in back], [],
		    [tuple(range(corners)), tuple(range(2 * corners - 1, corners - 1, -1))] +
		    [(corner, corners + corner, corners + (corner + 1) % corners, (corner + 1) % corners) for corner in range(corners)])
		mesh.materials.append(bpy.data.materials.get('tile-glaze') or bpy.data.materials.new('tile-glaze'))
		mesh.materials.append(bpy.data.materials.get('tile-body') or bpy.data.materials.new('tile-body'))
		for polygon in mesh.polygons:
			polygon.material_index = 0 if polygon.index == 0 else 1
		bpy.context.scene.collection.objects.link(bpy.data.objects.new(mesh.name, mesh))
	export('shards.glb', export_animations=False)


make_crate()
make_wok()
make_arm()
make_walker()
make_person()
make_elbow()
make_lander()
make_drawn_camera()
make_shards()
