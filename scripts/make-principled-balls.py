# Builds the principled BSDF's material balls in Blender, exports them to glTF for the test content,
# and renders the reference the engine's frame of them is compared with, headless, no window:
#
#   blender -b --factory-startup --python scripts/make-principled-balls.py
#
# Eight balls in a three by three grid before a grey wall, each with one of the Principled BSDF's
# lobes, as an artist sets them on the node: from the top left, transmission with an absorbing volume,
# clear coat, sheen; a plain dielectric, a metal, specular tint and IOR; anisotropy and emission.
# They are exported with the add-on (source/tools/blender/addons/jettison_gltf_export.py), which
# converts the anisotropy and the absorption to what glTF means. Subsurface has no ball: skin is for
# faces, and the face views draw it (docs/decisions.md, "Rendering"). One sun, a black world, and a
# camera placed as scene/principled.yaml's orbit camera places the engine's.
#
# It writes:
#   source/test/content/models/props/principled-balls.glb   the balls and the wall, the exporter's glTF
#   source/test/content/materials/debug/principled-*.material.yaml   their library materials: the core
#       values the exporter wrote, which the cook does not take from the glTF (docs/rendering.md, "The
#       material library"); the extensions it does take, so they are not in the files
#   source/test/frames/principled-blender.png   Cycles' render on the CPU, the reference
#   source/test/frames/principled-balls.json   each ball's disc in the frame, for the comparison
#
# scripts/compare-principled.py compares the engine's frame with the reference, ball by ball. The
# reference's choices (Cycles, the light paths, the view transform) are in docs/decisions.md,
# "Rendering". Cycles' seed and sample count are fixed, so its render is the same to the pixel each
# run; the exporter's is not to the byte (5.2.3 orders the triangles differently, and a normal's last
# bits), so a rerun moves the principled reference view at the meshlets' cuts, which is recorded again
# with scripts/capture.sh --references --update principled.
import json
import math
import os
import struct
import sys
import bpy
from bpy_extras.object_utils import world_to_camera_view
from mathutils import Vector

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
CONTENT = os.path.join(ROOT, 'source', 'test', 'content')
MODEL = os.path.join(CONTENT, 'models', 'props', 'principled-balls.glb')
MATERIALS = os.path.join(CONTENT, 'materials', 'debug')
FRAMES = os.path.join(ROOT, 'source', 'test', 'frames')
ADDONS = os.path.join(ROOT, 'source', 'tools', 'blender', 'addons')
ADDON = 'jettison_gltf_export'

# scripts/capture.sh's frame and scene/principled.yaml's camera: 45 degrees vertically, this far in
# front of the grid's centre, square on (Blender's -Y is glTF's +Z).
WIDTH = 960
HEIGHT = 540
FOV_Y = math.radians(45.0)
DISTANCE = 5.6

RADIUS = 0.5
SEGMENTS = 64
RINGS = 32
COLUMN_SPACING = 1.6
ROW_SPACING = 1.4
WALL_BEHIND = 1.6
WALL_SIZE = (12.0, 8.0)

# Towards the sun from the upper left, in front (Blender's axes); scene/principled.yaml's sun is placed
# along it in glTF's. Its strength is the engine's intensity: both are the irradiance.
SUN_TOWARDS = (-0.5, -0.8, 0.6)
SUN_STRENGTH = 3.0

# Enough samples that the noise left in a ball's mean is well under the comparison's tolerance.
SAMPLES = 1024
SEED = 0

# Each ball: its name, its column and row from the top left, and the node's inputs. Anything not named
# is the Principled BSDF's default.
BALLS = [
    ('transmission', 0, 0, {
        'Base Color': (1.0, 1.0, 1.0, 1.0), 'Roughness': 0.05, 'Transmission Weight': 1.0}),
    ('coat', 1, 0, {
        'Base Color': (0.6, 0.1, 0.08, 1.0), 'Roughness': 0.5, 'Coat Weight': 1.0,
        'Coat Roughness': 0.05}),
    ('sheen', 2, 0, {
        'Base Color': (0.05, 0.08, 0.3, 1.0), 'Roughness': 0.8, 'Sheen Weight': 1.0,
        'Sheen Roughness': 0.4, 'Sheen Tint': (0.9, 0.85, 1.0, 1.0)}),
    ('base', 0, 1, {'Base Color': (0.6, 0.1, 0.08, 1.0), 'Roughness': 0.5}),
    ('metal', 1, 1, {'Base Color': (0.95, 0.75, 0.35, 1.0), 'Metallic': 1.0, 'Roughness': 0.35}),
    ('specular', 2, 1, {
        'Base Color': (0.02, 0.02, 0.02, 1.0), 'Roughness': 0.3, 'IOR': 1.8,
        'Specular Tint': (1.0, 0.6, 0.2, 1.0)}),
    ('anisotropy', 0, 2, {
        'Base Color': (0.9, 0.9, 0.92, 1.0), 'Metallic': 1.0, 'Roughness': 0.4, 'Anisotropic': 0.8}),
    ('emission', 1, 2, {
        'Base Color': (0.05, 0.05, 0.05, 1.0), 'Roughness': 0.5,
        'Emission Color': (1.0, 0.45, 0.1, 1.0), 'Emission Strength': 1.5}),
]

# The transmission ball's volume: a metre through it, its diameter, absorbing towards amber.
THICKNESS = 2 * RADIUS
ABSORPTION_COLOR = (0.8, 0.5, 0.2, 1.0)
ABSORPTION_DENSITY = 1.0

WALL_COLOR = (0.5, 0.5, 0.5, 1.0)
WALL_ROUGHNESS = 0.8


def principled(name, inputs):
	material = bpy.data.materials.new(name)
	tree = material.node_tree
	bsdf = tree.nodes['Principled BSDF']
	for key, value in inputs.items():
		bsdf.inputs[key].default_value = value
	return material, tree, bsdf


def ball(name, column, row, inputs):
	x = (column - 1) * COLUMN_SPACING
	z = (1 - row) * ROW_SPACING
	bpy.ops.mesh.primitive_uv_sphere_add(
	    segments=SEGMENTS, ring_count=RINGS, radius=RADIUS, location=(x, 0.0, z))
	bpy.ops.object.shade_smooth()
	obj = bpy.context.object
	obj.name = obj.data.name = name
	material, tree, bsdf = principled('principled-' + name, inputs)
	if 'Anisotropic' in inputs:
		# The glTF's tangent is its first texture coordinate set's, so Cycles takes the same.
		tangent = tree.nodes.new('ShaderNodeTangent')
		tangent.direction_type = 'UV_MAP'
		tangent.uv_map = obj.data.uv_layers[0].name
		tree.links.new(tangent.outputs['Tangent'], bsdf.inputs['Tangent'])
	if 'Transmission Weight' in inputs:
		# The exporter reads the thickness from its glTF Material Output group, made as its menu makes
		# it, and the volume from the absorption on the output's Volume. The engine's refractive surfaces
		# cast no shadow.
		from io_scene_gltf2.blender.com.material_helpers import create_settings_group, get_gltf_node_name
		settings = tree.nodes.new('ShaderNodeGroup')
		settings.node_tree = create_settings_group(get_gltf_node_name())
		settings.inputs['Thickness'].default_value = THICKNESS
		absorption = tree.nodes.new('ShaderNodeVolumeAbsorption')
		absorption.inputs['Color'].default_value = ABSORPTION_COLOR
		absorption.inputs['Density'].default_value = ABSORPTION_DENSITY
		tree.links.new(absorption.outputs[0], tree.nodes['Material Output'].inputs['Volume'])
		obj.visible_shadow = False
	if 'Emission Strength' in inputs:
		# The engine's emission lights nothing but its own surface.
		obj.visible_diffuse = False
		obj.visible_glossy = False
		obj.visible_transmission = False
		material.cycles.emission_sampling = 'NONE'
	obj.data.materials.append(material)
	return obj


def wall():
	bpy.ops.mesh.primitive_plane_add(location=(0.0, WALL_BEHIND, 0.0), rotation=(math.pi / 2, 0.0, 0.0))
	obj = bpy.context.object
	obj.name = obj.data.name = 'wall'
	obj.scale = (WALL_SIZE[0] / 2, WALL_SIZE[1] / 2, 1.0)
	material, _, _ = principled('principled-wall', {'Base Color': WALL_COLOR, 'Roughness': WALL_ROUGHNESS})
	obj.data.materials.append(material)


def stage():
	scene = bpy.context.scene
	world = bpy.data.worlds.new('black')
	world.use_nodes = True
	world.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.0
	scene.world = world
	sun = bpy.data.lights.new('sun', 'SUN')
	sun.energy = SUN_STRENGTH
	sun.angle = 0.0
	light = bpy.data.objects.new('sun', sun)
	light.rotation_euler = Vector(SUN_TOWARDS).normalized().to_track_quat('Z', 'Y').to_euler()
	scene.collection.objects.link(light)
	camera = bpy.data.objects.new('camera', bpy.data.cameras.new('camera'))
	camera.location = (0.0, -DISTANCE, 0.0)
	camera.rotation_euler = (math.pi / 2, 0.0, 0.0)
	camera.data.sensor_fit = 'VERTICAL'
	camera.data.angle_y = FOV_Y
	scene.collection.objects.link(camera)
	scene.camera = camera
	render = scene.render
	render.engine = 'CYCLES'
	render.resolution_x = WIDTH
	render.resolution_y = HEIGHT
	render.resolution_percentage = 100
	render.image_settings.file_format = 'PNG'
	render.image_settings.color_mode = 'RGB'
	render.image_settings.color_depth = '8'
	cycles = scene.cycles
	cycles.device = 'CPU'
	cycles.samples = SAMPLES
	cycles.seed = SEED
	cycles.use_adaptive_sampling = False
	cycles.use_denoising = False
	# The engine lights a surface by the sun and its own emission alone, with no light from other
	# surfaces: no diffuse or glossy bounce, but the bounces through the glass and its volume.
	cycles.max_bounces = 8
	cycles.diffuse_bounces = 0
	cycles.glossy_bounces = 0
	cycles.transmission_bounces = 8
	cycles.transparent_max_bounces = 8
	cycles.volume_bounces = 0
	# The engine's tonemap, Khronos PBR Neutral, into sRGB, at its exposure of one.
	scene.view_settings.view_transform = 'Khronos PBR Neutral'
	scene.view_settings.look = 'None'
	scene.view_settings.exposure = 0.0
	scene.view_settings.gamma = 1.0
	scene.display_settings.display_device = 'sRGB'
	return camera


def export():
	sys.path.insert(0, ADDONS)
	import addon_utils
	addon_utils.enable(ADDON, default_set=True)
	bpy.ops.export_scene.gltf(
	    filepath=MODEL, export_format='GLB', export_cameras=False, export_lights=False,
	    export_animations=False, export_extras=False)


def glb_json(path):
	with open(path, 'rb') as glb:
		data = glb.read()
	length, kind = struct.unpack_from('<II', data, 12)
	assert kind == 0x4E4F534A, 'the first chunk of a GLB is its JSON'
	return json.loads(data[20:20 + length])


def number(value):
	return format(value, '.6g')


def vector(values):
	return '[' + ', '.join(number(v) for v in values) + ']'


def library_materials(gltf):
	# The core values the exporter wrote, with glTF's defaults where it left them out.
	for material in gltf['materials']:
		pbr = material.get('pbrMetallicRoughness', {})
		lines = [
		    '# Written by scripts/make-principled-balls.py from the glTF it exports, models/props/',
		    '# principled-balls.glb: the core values Blender\'s exporter wrote there, which the cook does not',
		    '# take from a glTF (docs/rendering.md, "The material library"); the extensions it takes there.',
		    'version: 1', 'program: mesh', 'parameters:',
		    '  - name: baseColor', '    value: ' + vector(pbr.get('baseColorFactor', [1, 1, 1, 1])),
		    '  - name: metallicRoughness', '    value: ' + vector(
		        [pbr.get('metallicFactor', 1), pbr.get('roughnessFactor', 1), 0, 0])]
		if 'emissiveFactor' in material:
			lines += ['  - name: emissive', '    value: ' + vector(material['emissiveFactor'] + [1])]
		with open(os.path.join(MATERIALS, material['name'] + '.material.yaml'), 'w') as out:
			out.write('\n'.join(lines) + '\n')


def discs(camera, balls):
	# Each ball's centre and radius in the frame's pixels, from the top left.
	scene = bpy.context.scene
	right = camera.matrix_world.to_3x3() @ Vector((1.0, 0.0, 0.0))
	result = []
	for obj in balls:
		centre = world_to_camera_view(scene, camera, obj.location)
		edge = world_to_camera_view(scene, camera, obj.location + right * RADIUS)
		result.append({
		    'name': obj.name, 'x': round(centre.x * WIDTH, 2), 'y': round((1 - centre.y) * HEIGHT, 2),
		    'radius': round((edge.x - centre.x) * WIDTH, 2)})
	return result


bpy.ops.wm.read_factory_settings(use_empty=True)
os.makedirs(os.path.dirname(MODEL), exist_ok=True)
balls = [ball(*b) for b in BALLS]
wall()
camera = stage()
export()
library_materials(glb_json(MODEL))
with open(os.path.join(FRAMES, 'principled-balls.json'), 'w') as out:
	json.dump(discs(camera, balls), out, indent=1)
	out.write('\n')
bpy.context.scene.render.filepath = os.path.join(FRAMES, 'principled-blender.png')
bpy.ops.render.render(write_still=True)
