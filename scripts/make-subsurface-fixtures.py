# Rebuilds the cook suite's two subsurface fixtures with Blender, headless, no window:
#
#   blender -b --factory-startup --python scripts/make-subsurface-fixtures.py
#
# subsurface-node.glb is a quad whose material, panel, has its subsurface set only on the Principled
# BSDF node, exported with the add-on (source/tools/blender/addons/jettison_gltf_subsurface.py).
# subsurface-props.glb is the same quad with the subsurface typed as custom properties, as
# docs/rendering.md's "The principled parameters" had before the add-on, exported with Custom
# Properties on and the add-on off. The cook suite checks that both cook to the same skin. The values
# are exact in single precision, so the two files carry the same numbers. Nothing is random.
import os
import sys
import bpy

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
OUT = os.path.join(ROOT, 'source', 'tools', 'cook', 'tests', 'data')
ADDONS = os.path.join(ROOT, 'source', 'tools', 'blender', 'addons')
ADDON = 'jettison_gltf_subsurface'

WEIGHT = 0.75
RADIUS = (1.0, 0.25, 0.125)
SCALE = 0.0625


def quad(node_subsurface):
	bpy.ops.wm.read_factory_settings(use_empty=True)
	bpy.ops.mesh.primitive_plane_add(size=1.0)
	mat = bpy.data.materials.new('panel')
	bsdf = mat.node_tree.nodes['Principled BSDF']
	if node_subsurface:
		bsdf.inputs['Subsurface Weight'].default_value = WEIGHT
		bsdf.inputs['Subsurface Radius'].default_value = RADIUS
		bsdf.inputs['Subsurface Scale'].default_value = SCALE
	else:
		mat['subsurfaceWeight'] = WEIGHT
		mat['subsurfaceRadius'] = list(RADIUS)
		mat['subsurfaceScale'] = SCALE
	bpy.context.object.data.materials.append(mat)


def export(name, **options):
	bpy.ops.export_scene.gltf(
	    filepath=os.path.join(OUT, name), export_format='GLB', export_cameras=False,
	    export_lights=False, export_animations=False, **options)


os.makedirs(OUT, exist_ok=True)
sys.path.insert(0, ADDONS)
import addon_utils
quad(False)
export('subsurface-props.glb', export_extras=True)
quad(True)
addon_utils.enable(ADDON, default_set=True)
export('subsurface-node.glb', export_extras=False)
