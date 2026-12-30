# Draws scene/red-wall.yaml by paths in Blender, for what bounces of a room's light to be judged by (docs/rendering.md,
# "Rooms lit by probes"), headless, no window:
#
#   blender -b --factory-startup --python scripts/red-wall-reference.py
#   blender -b --factory-startup --python scripts/red-wall-reference.py -- <the engine's frame.png>
#
# The first builds the scene file's boxes, its lamp and its camera, so the two rooms are one, and writes Cycles' render to
# source/test/frames/red-wall-blender.png. The lamp is a square that sends out its lumens over pi and its area, in nits, and
# the picture is in the exposure's whites, as the engine's linear view is. The second compares that view with it:
#
#   scripts/capture.sh build/red-wall.png --scene build/clang-headless/source/test/content/scene/red-wall.yaml \
#       --ray-shadows --ambient-occlusion --run 'view linear'
#
# by the mean light of a part of each surface, in nits. Cycles' seed and samples are fixed.
import math
import os
import sys

import bpy
import numpy
import yaml
from mathutils import Euler, Matrix, Vector

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
SCENE = os.path.join(ROOT, 'source', 'test', 'content', 'scene', 'red-wall.yaml')
REFERENCE = os.path.join(ROOT, 'source', 'test', 'frames', 'red-wall-blender.png')
WIDTH, HEIGHT = 960, 540
SAMPLES = 512
BOUNCES = 32

# mesh.program.yaml's roughness where a material gives none, and a dielectric's reflectance of 4%.
ROUGHNESS = 0.6
IOR = 1.5

# Parts of the frame, in its pixels from the top left: x, y, width, height.
PARTS = {
    'red wall': (60, 200, 120, 120),
    'ceiling, left': (260, 40, 80, 30),
    'ceiling, right': (620, 40, 80, 30),
    'far wall, left': (310, 150, 60, 60),
    'far wall, middle': (460, 180, 80, 80),
    'far wall, right': (590, 180, 60, 80),
    'right wall': (760, 180, 120, 120),
    'tall box, front': (360, 300, 70, 100),
    'low box, front': (560, 430, 100, 70),
    'floor': (380, 480, 100, 40),
    "floor, in the tall box's shadow": (260, 430, 60, 20),
    'far corner': (306, 130, 16, 200),
    # Where surfaces meet, which the parts above miss.
    'edge: far wall, top': (440, 127, 80, 3),
    'edge: far wall, a little down': (440, 137, 80, 4),
    'edge: far wall, foot': (460, 393, 60, 3),
    'edge: far wall by the right one': (655, 240, 5, 40),
    'edge: right wall, foot': (760, 470, 20, 20),
    'edge: low box, foot': (560, 515, 60, 4),
    'edge: top right corner': (648, 128, 8, 8),
}

# The engine's Y is up and Blender's Z.
TO_BLENDER = Matrix(((1, 0, 0, 0), (0, 0, -1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))


def placed(transform):
    turn = Euler(transform.get('rotation', (0, 0, 0)), 'XYZ').to_matrix().to_4x4()
    return (TO_BLENDER @ Matrix.Translation(Vector(transform.get('translation', (0, 0, 0)))) @ turn
            @ Matrix.Diagonal((*transform.get('scale', (1, 1, 1)), 1)))


def exposure_white(entities):
    value = next(entity['exposure']['value'] for entity in entities if 'exposure' in entity)
    return 1.2 * 2.0 ** value


def material(name, color):
    made = bpy.data.materials.new(name)
    made.use_nodes = True
    node = made.node_tree.nodes['Principled BSDF']
    node.inputs['Base Color'].default_value = (*color, 1)
    node.inputs['Roughness'].default_value = ROUGHNESS
    node.inputs['IOR'].default_value = IOR
    return made


def build(entities):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    at = {entity['id']: entity.get('transform', {}).get('translation', (0, 0, 0)) for entity in entities}
    white = exposure_white(entities)
    for entity in entities:
        mesh = entity.get('mesh')
        if mesh and 'emissiveScale' not in mesh:
            bpy.ops.mesh.primitive_cube_add(size=2)
            bpy.context.object.matrix_world = placed(entity['transform'])
            bpy.context.object.data.materials.append(material(entity['id'], mesh['color']))
        light = entity.get('light')
        if light:
            # A panel shines along its -Z, on one side alone.
            bpy.ops.mesh.primitive_plane_add(size=1)
            matrix = placed(entity['transform']) @ Matrix.Diagonal((light['length'], light['width'], 1, 1))
            bpy.context.object.matrix_world = matrix
            shines = bpy.data.materials.new('lamp')
            shines.use_nodes = True
            nodes, links = shines.node_tree.nodes, shines.node_tree.links
            nodes.clear()
            glow = nodes.new('ShaderNodeEmission')
            nits = light['lumens'] / (math.pi * light['length'] * light['width'])
            glow.inputs['Color'].default_value = (*light['color'], 1)
            glow.inputs['Strength'].default_value = nits / white
            black = nodes.new('ShaderNodeEmission')
            black.inputs['Strength'].default_value = 0
            mix = nodes.new('ShaderNodeMixShader')
            links.new(nodes.new('ShaderNodeNewGeometry').outputs['Backfacing'], mix.inputs[0])
            links.new(black.outputs[0], mix.inputs[1])
            links.new(glow.outputs[0], mix.inputs[2])
            links.new(mix.outputs[0], nodes.new('ShaderNodeOutputMaterial').inputs['Surface'])
            bpy.context.object.data.materials.append(shines)
        if 'camera' in entity:
            orbit = entity['camera']['orbit']
            assert orbit['yaw'] == 0 and orbit['pitch'] == 0
            target = Vector(at[orbit['target']])
            camera = bpy.data.objects.new('camera', bpy.data.cameras.new('camera'))
            camera.matrix_world = TO_BLENDER @ Matrix.Translation(target + Vector((0, 0, orbit['distance'])))
            camera.data.sensor_fit = 'VERTICAL'
            camera.data.angle_y = math.radians(entity['camera']['fov'])
            camera.data.clip_start = entity['camera']['near']
            scene.collection.objects.link(camera)
            scene.camera = camera


def render():
    scene = bpy.context.scene
    scene.world = bpy.data.worlds.new('black')
    scene.world.color = (0, 0, 0)
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = SAMPLES
    scene.cycles.use_adaptive_sampling = False
    scene.cycles.use_denoising = False
    scene.cycles.seed = 0
    scene.cycles.max_bounces = BOUNCES
    scene.cycles.diffuse_bounces = BOUNCES
    scene.cycles.glossy_bounces = BOUNCES
    scene.cycles.sample_clamp_indirect = 0
    scene.render.threads_mode = 'FIXED'
    scene.render.threads = 8
    scene.render.resolution_x, scene.render.resolution_y = WIDTH, HEIGHT
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = 'Standard'
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGB'
    scene.render.filepath = os.path.abspath(REFERENCE)
    bpy.ops.render.render(write_still=True)


def linear(path):
    image = bpy.data.images.load(os.path.abspath(path))
    assert tuple(image.size) == (WIDTH, HEIGHT), f'{path} is not {WIDTH}x{HEIGHT}'
    coded = numpy.array(image.pixels[:]).reshape(HEIGHT, WIDTH, image.channels)[::-1, :, :3]
    return numpy.where(coded <= 0.04045, coded / 12.92, ((coded + 0.055) / 1.055) ** 2.4)


def compare(path, white):
    ours, theirs = linear(path) * white, linear(REFERENCE) * white
    print(f'{"":34}{"engine, nits":>24}{"Cycles, nits":>24}{"of it":>8}')
    for name, (x, y, width, height) in PARTS.items():
        a, b = (each[y:y + height, x:x + width].reshape(-1, 3).mean(axis=0) for each in (ours, theirs))
        shown = [''.join(f'{value:8.2f}' for value in each) for each in (a, b)]
        print(f'{name:34}{shown[0]}{shown[1]}{a.mean() / b.mean():8.2f}')
    lit = theirs.max(axis=2) < 0.98 * white
    print(f'the frame but what is white: {ours[lit].mean():.2f} for {theirs[lit].mean():.2f} nits, and a pixel is off by '
          f'{numpy.abs(ours[lit] - theirs[lit]).mean() / theirs[lit].mean():.1%} in the mean')


def main():
    with open(SCENE, encoding='utf-8') as file:
        entities = yaml.safe_load(file)['entities']
    given = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    if given:
        compare(given[0], exposure_white(entities))
        return
    build(entities)
    render()


main()
