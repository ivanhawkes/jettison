# Rebuilds the cook suite's fixtures of the Blender add-on's export with Blender, headless, no window:
#
#   blender -b --factory-startup --python scripts/make-export-fixtures.py
#
# subsurface-node.glb is a quad whose material, panel, has its subsurface set only on the Principled
# BSDF node, exported with the add-on (source/tools/blender/addons/jettison_gltf_export.py).
# subsurface-props.glb is the same quad with the subsurface typed as custom properties, as
# docs/rendering.md's "The principled parameters" had before the add-on, exported with Custom
# Properties on and the add-on off. The cook suite checks that both cook to the same skin. The values
# are exact in single precision, so the two files carry the same numbers.
#
# subsurface-override-off.glb and subsurface-override-on.glb are the quad with other values on the
# node and the subsurface typed as custom properties over them, exported with the add-on, Custom
# Properties off and on; the cook suite checks that the typed values win in both.
#
# export-conversion.glb is the quad with an anisotropic, transmitting panel over a Volume Absorption,
# exported with the add-on, which converts Blender's anisotropy and absorption to what glTF means; the
# cook suite checks the converted values against the formulas.
#
# rooms-and-doors.glb is a hull with a cabin of two boxes and a hatch, empties made as
# docs/rooms-and-doors.md says: moved, turned and scaled, hung on the hull, and the second of a name given
# its .001 by Blender. The cook suite checks where the rig has them. Nothing is random.
import math
import os
import sys
import bpy

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
OUT = os.path.join(ROOT, 'source', 'tools', 'cook', 'tests', 'data')
ADDONS = os.path.join(ROOT, 'source', 'tools', 'blender', 'addons')
ADDON = 'jettison_gltf_export'

WEIGHT = 0.75
RADIUS = (1.0, 0.25, 0.125)
SCALE = 0.0625

# The node's values the override fixtures' custom properties stand over.
NODE_WEIGHT = 0.25
NODE_RADIUS = (0.5, 0.5, 0.5)
NODE_SCALE = 0.5

# The conversion's panel: Blender's roughness and Anisotropic, the volume's thickness, and its
# absorption's colour and density.
ROUGHNESS = 0.5
ANISOTROPIC = 0.8
THICKNESS = 0.5
ABSORPTION_COLOR = (0.8, 0.5, 0.2, 1.0)
ABSORPTION_DENSITY = 2.0


def quad(node=None, typed=False):
	# node: the node's (weight, radius, scale), or None to leave its defaults; typed: the fixtures'
	# values typed as custom properties.
	bpy.ops.wm.read_factory_settings(use_empty=True)
	bpy.ops.mesh.primitive_plane_add(size=1.0)
	mat = bpy.data.materials.new('panel')
	bsdf = mat.node_tree.nodes['Principled BSDF']
	if node:
		bsdf.inputs['Subsurface Weight'].default_value = node[0]
		bsdf.inputs['Subsurface Radius'].default_value = node[1]
		bsdf.inputs['Subsurface Scale'].default_value = node[2]
	if typed:
		mat['subsurfaceWeight'] = WEIGHT
		mat['subsurfaceRadius'] = list(RADIUS)
		mat['subsurfaceScale'] = SCALE
	bpy.context.object.data.materials.append(mat)


def conversion_quad():
	bpy.ops.wm.read_factory_settings(use_empty=True)
	bpy.ops.mesh.primitive_plane_add(size=1.0)
	mat = bpy.data.materials.new('panel')
	tree = mat.node_tree
	bsdf = tree.nodes['Principled BSDF']
	bsdf.inputs['Roughness'].default_value = ROUGHNESS
	bsdf.inputs['Anisotropic'].default_value = ANISOTROPIC
	bsdf.inputs['Transmission Weight'].default_value = 1.0
	from io_scene_gltf2.blender.com.material_helpers import create_settings_group, get_gltf_node_name
	settings = tree.nodes.new('ShaderNodeGroup')
	settings.node_tree = create_settings_group(get_gltf_node_name())
	settings.inputs['Thickness'].default_value = THICKNESS
	absorption = tree.nodes.new('ShaderNodeVolumeAbsorption')
	absorption.inputs['Color'].default_value = ABSORPTION_COLOR
	absorption.inputs['Density'].default_value = ABSORPTION_DENSITY
	tree.links.new(absorption.outputs[0], tree.nodes['Material Output'].inputs['Volume'])
	bpy.context.object.data.materials.append(mat)


def rooms_and_doors():
	bpy.ops.wm.read_factory_settings(use_empty=True)
	bpy.ops.mesh.primitive_cube_add(size=2.0, location=(0.0, 0.0, 1.0))
	hull = bpy.context.object
	hull.name = 'hull'
	for name, place, turn, scale in (
	    ('room-ship.cabin', (1.0, 2.0, 1.5), 30.0, (2.0, 3.0, 1.0)),
	    ('room-ship.cabin', (1.0, 6.0, 1.5), 0.0, (1.0, 1.0, 1.0)),
	    ('door-hatch', (3.0, 2.0, 1.0), 30.0, (0.125, 0.5, 1.0))):
		bpy.ops.object.empty_add(type='CUBE', location=place, rotation=(0.0, 0.0, math.radians(turn)))
		empty = bpy.context.object
		empty.scale = scale
		empty.name = name
		empty.select_set(True)
		hull.select_set(True)
		bpy.context.view_layer.objects.active = hull
		bpy.ops.object.parent_set(type='OBJECT', keep_transform=True)
		bpy.ops.object.select_all(action='DESELECT')


def export(name, **options):
	bpy.ops.export_scene.gltf(
	    filepath=os.path.join(OUT, name), export_format='GLB', export_cameras=False,
	    export_lights=False, export_animations=False, **options)


os.makedirs(OUT, exist_ok=True)
sys.path.insert(0, ADDONS)
import addon_utils
quad(typed=True)
export('subsurface-props.glb', export_extras=True)
quad(node=(WEIGHT, RADIUS, SCALE))
addon_utils.enable(ADDON, default_set=True)
export('subsurface-node.glb', export_extras=False)
for extras in (False, True):
	quad(node=(NODE_WEIGHT, NODE_RADIUS, NODE_SCALE), typed=True)
	addon_utils.enable(ADDON, default_set=True)
	export(f'subsurface-override-{"on" if extras else "off"}.glb', export_extras=extras)
conversion_quad()
addon_utils.enable(ADDON, default_set=True)
export('export-conversion.glb', export_extras=False)
rooms_and_doors()
export('rooms-and-doors.glb')
