"""The clothes add-on in Blender with no window: python3 -m pytest on this file. Each case is a function here that
Blender runs by its name, and the file it exported is judged outside."""
import json
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def start():
    import addon_utils
    import bpy
    sys.path.insert(0, os.path.join(HERE, 'addons'))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    addon_utils.enable('jettison_clothes', default_set=True)
    import jettison_clothes as clothes
    return bpy, clothes


def cape(bpy, clothes):
    # A sheet that hangs from a bone, held along its top and loose at its foot, on a rod about the bone.
    from mathutils import Vector
    bpy.ops.object.armature_add()
    rig = bpy.context.object
    clothes.add_capsule(rig, 'Bone', Vector((0, 0, 0)), Vector((0, 0, 1)), 0.1)
    bpy.ops.mesh.primitive_grid_add(x_subdivisions=2, y_subdivisions=2, size=1, rotation=(1.5707963, 0, 0))
    sheet = bpy.context.object
    bpy.ops.object.transform_apply()
    sheet.name = sheet.data.name = 'Cape'
    sheet.parent = rig
    sheet.modifiers.new('Rig', 'ARMATURE').object = rig
    sheet.vertex_groups.new(name='Bone').add(range(9), 1.0, 'REPLACE')
    loose = sheet.vertex_groups.new(name=clothes.LOOSE)
    for vertex in sheet.data.vertices:
        loose.add([vertex.index], 0.5 - vertex.co.z, 'REPLACE')
    sheet.jettison_garment.worn, sheet.jettison_garment.cloth, sheet.jettison_garment.reach = True, 'silk', 0.4
    return sheet


def export(bpy, path, **settings):
    assert bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', **settings) == {'FINISHED'}


def blender_cape(path):
    bpy, clothes = start()
    sheet = cape(bpy, clothes)
    sheet.data.attributes.new('_MINE', 'FLOAT', 'POINT')
    names = [each.name for each in sheet.data.attributes]
    export(bpy, path)
    # The artist's file is as it was, whatever the export needed.
    assert [each.name for each in sheet.data.attributes] == names


def blender_all(path):
    bpy, clothes = start()
    cape(bpy, clothes).data.attributes.new('_MINE', 'FLOAT', 'POINT')
    export(bpy, path, export_attributes=True)


def blender_none(path):
    bpy, clothes = start()
    sheet = cape(bpy, clothes)
    sheet.jettison_garment.worn = False
    sheet.data.attributes.new('_MINE', 'FLOAT', 'POINT')
    export(bpy, path)


def run(case, folder):
    # In folders of its own, so that the user's Blender is neither read nor changed.
    own = {'BLENDER_USER_RESOURCES': str(folder / 'blender'), 'XDG_CACHE_HOME': str(folder / 'cache')}
    path = folder / f'{case}.glb'
    done = subprocess.run(
        ['blender', '--background', '--factory-startup', '--python-exit-code', '1', '--python',
         os.path.abspath(__file__), '--', case, str(path)],
        check=False, env={**os.environ, **own}, capture_output=True, text=True, timeout=300)
    assert done.returncode == 0, done.stdout[-3000:] + done.stderr[-3000:]
    data = path.read_bytes()
    length, = struct.unpack_from('<I', data, 12)
    return json.loads(data[20:20 + length]), data[28 + length:]


if 'bpy' in sys.modules:
    case, path = sys.argv[sys.argv.index('--') + 1:]
    globals()[f'blender_{case}'](path)
    sys.exit()

import shutil

import pytest

pytestmark = pytest.mark.skipif(shutil.which('blender') is None, reason='no blender')


def test_a_garment_is_marked_with_how_free_it_is_and_the_body_it_lies_on(tmp_path):
    file, data = run('cape', tmp_path)
    mesh, = file['meshes']
    assert mesh['extras'] == {'garment': {'cloth': 'silk', 'reach': 0.4}}
    attributes = mesh['primitives'][0]['attributes']
    assert '_FREE' in attributes and '_MINE' not in attributes

    def values(name, components):
        accessor = file['accessors'][attributes[name]]
        start = file['bufferViews'][accessor['bufferView']].get('byteOffset', 0) + accessor.get('byteOffset', 0)
        return [struct.unpack_from(f'<{components}f', data, start + index * 4 * components)
                for index in range(accessor['count'])]

    for (free,), (_, height, _) in zip(values('_FREE', 1), values('POSITION', 3), strict=True):
        assert abs(free - (0.5 - height)) < 1.0e-6

    # A rod a metre long and 10 cm round, its ends as round: half of it is 60 cm, and its middle the bone's.
    rod, = (node for node in file['nodes'] if node['name'] == 'capsule-Bone')
    assert [round(size, 5) for size in rod['scale']] == [0.1, 0.6, 0.1]
    assert [round(place, 5) for place in rod['translation']] == [0, 0.5, 0]
    bone, = (node for node in file['nodes'] if node['name'] == 'Bone')
    assert file['nodes'].index(rod) in bone['children']


def test_an_artists_own_attributes_go_only_where_the_export_asks_for_them(tmp_path):
    asked, _ = run('all', tmp_path)
    attributes = asked['meshes'][0]['primitives'][0]['attributes']
    assert '_FREE' in attributes and '_MINE' in attributes
    plain, _ = run('none', tmp_path)
    assert 'extras' not in plain['meshes'][0]
    assert not {'_FREE', '_MINE'} & set(plain['meshes'][0]['primitives'][0]['attributes'])
