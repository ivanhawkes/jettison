"""The ground add-on over a copy of the ground sample's hills, in Blender with no window: python3 -m pytest on this
file. Each case is a function here that Blender runs by its name, and what it left on the disk is judged outside."""
import json
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.join(HERE, '..', '..', 'samples', 'ground', 'assets')
LIBRARY = os.path.join(HERE, '..', '..', 'test', 'content')
CLUSTERS = ('r-1-c-1', 'r-1-c0', 'r0-c-1', 'r0-c0')


def start(content, place=(0, -1)):
    import addon_utils
    import bpy
    sys.path.insert(0, os.path.join(HERE, 'addons'))
    addon_utils.enable('jettison_ground', default_set=True)
    import jettison_ground as ground
    ground.preferences().library = LIBRARY
    ground.preferences().ktx = os.environ.get('GROUND_KTX', '')
    opened = bpy.ops.ground.open(
        filepath=os.path.join(content, 'terrain', 'hills.terrain.yaml'), row=place[0], column=place[1])
    assert opened == {'FINISHED'}
    return bpy, ground, ground.ground_object()


def refused(call, words):
    try:
        call()
    except (RuntimeError, TypeError) as error:
        assert words in str(error), error
        return
    raise AssertionError(f'not refused: {words}')


def mask_of(obj, name):
    return obj.jettison_ground.materials[name].mask


def set_texel(image, row, column, value):
    # By the file's rows, the first northernmost.
    at = ((image.size[1] - 1 - row) * image.size[0] + column) * 4
    image.pixels[at:at + 3] = [value / 255] * 3


def blender_untouched(content):
    for place in ((0, -1), (-1, -1), (-1, 0), (0, 0)):
        bpy, ground, obj = start(content, place)
        assert ground.save_cluster(obj) == ({}, [])
    # What is done and taken back is no change either.
    mask = mask_of(obj, 'gravel')
    was = mask.pixels[0]
    mask.pixels[0] = 1.0 - was
    obj.data.vertices[3000].co.z += 1.0
    assert len(ground.changed_files(obj, [])) == 2
    mask.pixels[0] = was
    obj.data.vertices[3000].co.z -= 1.0
    assert bpy.ops.ground.save() == {'FINISHED'}


def blender_edited(content):
    # The south-west cluster: its northern edge and its eastern one are shared, and its north-east corner is in all four.
    bpy, ground, obj = start(content)
    points = obj.data.vertices
    for row, column in ((0, 256), (0, 10), (20, 256), (100, 100)):
        points[row * 257 + column].co.z += 0.25
    set_texel(mask_of(obj, 'gravel'), 3, 500, 77)
    assert bpy.ops.ground.save() == {'FINISHED'}
    # Undoing goes back past what the object remembers of its files, and is not taken for another program's change.
    digests = obj.jettison_ground.digests
    points[100 * 257 + 100].co.z += 0.25
    assert bpy.ops.ground.save() == {'FINISHED'}
    obj.jettison_ground.digests = digests
    points[100 * 257 + 100].co.z -= 0.25
    assert bpy.ops.ground.save() == {'FINISHED'}
    assert ground.changed_files(obj, []) == {} and not ground.changed_on_disk(obj.jettison_ground)
    # A neighbour shown has the shared samples as they now are.
    north = next(each for each in bpy.data.objects if each.name.startswith('ground r-1-c-1'))
    assert abs(north.data.vertices[-1].co.z - points[256].co.z) < 1.0e-6
    assert ground.save_cluster(obj) == ({}, [])


def blender_places(content):
    # The mesh and its paint stand where the game has them.
    bpy, ground, obj = start(content)
    terrain = ground.Terrain(obj.jettison_ground.path)
    samples = terrain.read_heights((0, -1))
    point = obj.matrix_world @ obj.data.vertices[30 * 257 + 200].co
    assert tuple(point)[:2] == (-256 + 200, -30)
    assert abs(point.z - (-16 + samples[30, 200] * 0.001)) < 1.0e-5
    assert all(face.normal.z > 0 for face in obj.data.polygons)
    face = obj.data.polygons[30 * 256 + 200]
    uvs = [obj.data.uv_layers[0].uv[loop].vector for loop in face.loop_indices]
    assert min(uv.x for uv in uvs) == 200 / 256 and max(uv.y for uv in uvs) == 1 - 30 / 256
    assert bpy.ops.ground.sculpt() == {'FINISHED'} and bpy.context.mode == 'SCULPT'
    assert bpy.context.tool_settings.sculpt.lock_x and bpy.context.tool_settings.sculpt.lock_y
    assert bpy.ops.ground.paint(material='gravel') == {'FINISHED'} and bpy.context.mode == 'PAINT_TEXTURE'
    assert bpy.context.tool_settings.image_paint.canvas == mask_of(obj, 'gravel')
    # The neighbours are seen and cannot be picked.
    assert sorted(each.hide_select for each in bpy.data.collections['Jettison ground'].objects) == [False] + [True] * 3


def blender_failed(content):
    bpy, ground, obj = start(content)
    obj.data.vertices[0].co.z += 0.25
    set_texel(mask_of(obj, 'gravel'), 3, 500, 77)
    wanted = len(ground.changed_files(obj, []))
    write, calls = ground.write_png, []

    def full(path, pixels):
        calls.append(path)
        if len(calls) == wanted:
            with open(path, 'wb') as file:
                file.write(b'half')
            raise OSError('No space left on device')
        write(path, pixels)

    ground.write_png = full
    refused(bpy.ops.ground.save, 'No space left')
    assert len(calls) == wanted > 1
    assert len(ground.changed_files(obj, [])) == wanted


def blender_refused(content):
    import numpy
    bpy, ground, obj = start(content)
    terrain = ground.Terrain(obj.jettison_ground.path)
    path = terrain.heights_file((0, -1))
    # Something else has written the file since.
    theirs = terrain.read_heights((0, -1)).copy()
    theirs[50, 50] += 5
    ground.write_all({path: theirs})
    obj.data.vertices[60 * 257 + 60].co.z += 1.0
    refused(bpy.ops.ground.save, 'changed since they were opened: hills/r0-c-1.png')
    refused(lambda: bpy.ops.ground.open(filepath=terrain.path, row=0, column=0), 'not saved: hills/r0-c-1.png')
    assert ground.ground_object() == obj
    assert bpy.ops.ground.save(overwrite=True) == {'FINISHED'}
    assert terrain.read_heights((0, -1))[50, 50] == theirs[50, 50] - 5

    # Out of the range, and sideways.
    obj.data.vertices[60 * 257 + 60].co.z = 1000.0
    obj.data.vertices[60 * 257 + 62].co.x += 0.4
    files, notes = ground.save_cluster(obj)
    assert terrain.read_heights((0, -1))[60, 60] == 65535
    assert len(notes) == 2 and '1 points were moved sideways' in notes[0] and '1 points are outside' in notes[1]
    obj.data.vertices[5].co.z = numpy.nan
    refused(bpy.ops.ground.save, 'no height')
    obj.data.vertices[5].co.z = 0.0
    obj.modifiers.new('Subdivision', 'SUBSURF')
    refused(bpy.ops.ground.save, 'modifiers')
    obj.modifiers.clear()
    obj.data.vertices.add(1)
    refused(bpy.ops.ground.save, 'points were added')
    refused(lambda: bpy.ops.ground.open(filepath=terrain.path, row=7, column=0, discard=True), 'no cluster r7-c0')
    # Its spacing means other heights.
    text = open(terrain.path, encoding='utf-8').read()
    with open(terrain.path, 'w', encoding='utf-8') as file:
        file.write(text.replace('spacing: 1', 'spacing: 2'))
    refused(bpy.ops.ground.save, 'Open it again')


def blender_material(content):
    bpy, ground, obj = start(content)
    refused(lambda: bpy.ops.ground.add_material(material='gravel'), 'not found')
    assert bpy.ops.ground.add_material(material='tarmac') == {'FINISHED'}
    # A road is painted in it, and the dirt here taken away.
    set_texel(mask_of(obj, 'tarmac'), 100, 50, 255)
    dirt = mask_of(obj, 'dirt')
    dirt.pixels.foreach_set([0.0, 0.0, 0.0, 1.0] * (len(dirt.pixels) // 4))
    assert bpy.ops.ground.save() == {'FINISHED'}
    assert ground.save_cluster(obj) == ({}, [])
    # A rule edited by hand is taken up by the next save.
    terrain = ground.Terrain(obj.jettison_ground.path)
    text = open(terrain.path, encoding='utf-8').read()
    with open(terrain.path, 'w', encoding='utf-8') as file:
        file.write(text.replace('[24, 31]', '[20, 31]'))
    assert ground.save_cluster(obj) == ({}, [])
    assert '[20.0, 31.0]' in obj.jettison_ground.laid


def blender_blend_file(content):
    # Paint that is not saved to the ground is kept by the .blend file.
    bpy, ground, obj = start(content)
    set_texel(mask_of(obj, 'gravel'), 3, 500, 77)
    path = os.path.join(content, 'hills.blend')
    bpy.ops.wm.save_as_mainfile(filepath=path)
    bpy.ops.wm.open_mainfile(filepath=path)
    obj = ground.ground_object()
    (changed, paint), = ground.changed_files(obj, []).items()
    assert changed.endswith('gravel/r0-c-1.png') and paint[3, 500] == 77


def blender_live(content):
    bpy, ground, obj = start(content)
    live = content + '-live'
    ground.preferences().live = live
    set_texel(mask_of(obj, 'gravel'), 3, 500, 77)
    dirt = mask_of(obj, 'dirt')
    dirt.pixels.foreach_set([0.0, 0.0, 0.0, 1.0] * (len(dirt.pixels) // 4))
    files, notes = ground.save_cluster(obj)
    assert len(files) == 2 and notes == []
    ground.preferences().live = content + '-nowhere'
    set_texel(mask_of(obj, 'gravel'), 3, 500, 78)
    files, (note,) = ground.save_cluster(obj)
    assert len(files) == 1 and 'has no terrain/hills.terrain.yaml' in note


class Layout:
    # What a panel draws with, held to Blender's own lists, since a run with no window draws nothing.
    def __init__(self, drawn):
        self.drawn = drawn

    def nested(self, **_):
        return self

    column = grid_flow = nested

    def separator(self):
        pass

    def label(self, text='', icon='NONE'):
        self.known('label', icon)
        self.drawn.append(text)

    def prop(self, data, name):
        self.drawn.append(data.bl_rna.properties[name].name)

    def operator(self, name, text=None, icon='NONE', depress=False):
        import bpy
        import types
        self.known('operator', icon)
        module, function = name.split('.')
        operator = getattr(bpy.ops, module)
        properties = getattr(operator, function).get_rna_type().properties
        self.drawn.append((text or properties.data.name, depress))

        class Settings(types.SimpleNamespace):
            def __setattr__(_, key, value):
                assert key in properties, key
        return Settings()

    def known(self, function, icon):
        import bpy
        assert icon in bpy.types.UILayout.bl_rna.functions[function].parameters['icon'].enum_items, icon


def blender_panel(content):
    import types
    import bpy as before
    drawn = []

    def draw(ground, name):
        drawn.clear()
        getattr(ground, name).draw(types.SimpleNamespace(layout=Layout(drawn)), before.context)
        return drawn

    bpy, ground, obj = start(content)
    bpy.ops.ground.paint(material='gravel')
    assert draw(ground, 'GROUND_PT_ground')[:12] == [
        ('Open Ground', False), ('Save Ground', False), 'hills, r0-c-1',
        '', ('r-1-c-1', False), ('r-1-c0', False), '', ('r0-c-1', True), ('r0-c0', False), '', '', '']
    assert drawn[12:19] == [
        ('Sculpt', False), 'Paint, the last over the others', ('grass', False), ('dirt (slope 17 to 24)', False),
        ('rock (slope 24 to 31)', False), ('ground-proving', False), ('gravel', True)]
    # What could not be read is said.
    assert drawn[19] == ('Add Material', False) and len(drawn) == 25 and 'no-ktx' in drawn[20]
    assert draw(ground, 'GROUND_PT_folders') == ['Library', 'Live', 'ktx']
    ground.close_cluster()
    assert draw(ground, 'GROUND_PT_ground') == [('Open Ground', False)]
    # As a button of the map does, and the save's.
    path = os.path.join(content, 'terrain', 'hills.terrain.yaml')
    bpy.ops.ground.open(filepath=path, row=0, column=0)
    assert bpy.ops.ground.open('INVOKE_DEFAULT', filepath=path, row=0, column=-1, is_move=True) == {'FINISHED'}
    assert ground.ground_object().name == 'ground r0-c-1'
    assert bpy.ops.ground.save('INVOKE_DEFAULT') == {'FINISHED'}
    asked = bpy.types.WindowManager.bl_rna.functions['invoke_confirm'].parameters
    assert {'title', 'message', 'confirm_text', 'icon'} <= set(asked.keys())


def blender_yaml(content):
    _, ground, _ = start(content)
    with open(os.environ['GROUND_EXPECTED'], encoding='utf-8') as file:
        for path, expected in json.load(file).items():
            assert ground.read_yaml(path) == expected, path


def blender_textures(content):
    bpy, ground, obj = start(content)
    assert obj.jettison_ground.unread == ''
    blend = next(node.node_tree for node in obj.data.materials[0].node_tree.nodes if node.type == 'GROUP')
    textures = {node.image for node in blend.nodes if node.type == 'TEX_IMAGE'}
    # Five materials, of a colour and a surface each.
    assert len(textures) == 10 and all(len(image.pixels) > 0 for image in textures)
    grass = next(node.image for node in blend.nodes
                 if node.type == 'TEX_IMAGE' and node.image.colorspace_settings.name == 'sRGB')
    assert tuple(grass.size) == (1024, 1024) and grass.alpha_mode == 'CHANNEL_PACKED'


if 'bpy' in sys.modules:
    globals()[f'blender_{sys.argv[-2]}'](sys.argv[-1])
    sys.exit(0)


import numpy as np
import pytest
import yaml
from PIL import Image

pytestmark = pytest.mark.skipif(shutil.which('blender') is None, reason='no blender')


@pytest.fixture
def content(tmp_path):
    root = tmp_path / 'content'
    for folder in ('terrain', 'materials', 'textures'):
        shutil.copytree(os.path.join(ASSETS, folder), root / folder)
    return root


def run(case, content, **environment):
    # In folders of its own, so that the user's Blender is neither read nor changed.
    own = {'BLENDER_USER_RESOURCES': str(content.parent / 'blender'), 'XDG_CACHE_HOME': str(content.parent / 'cache')}
    # A file that is not there is no tool, and the ground is then drawn in flat colours, which is quicker.
    own['GROUND_KTX'] = str(content.parent / 'no-ktx')
    done = subprocess.run(
        ['blender', '--background', '--factory-startup', '--python-exit-code', '1', '--python',
         os.path.abspath(__file__), '--', case, str(content)],
        env={**os.environ, **own, **environment}, capture_output=True, text=True, timeout=300)
    assert done.returncode == 0, done.stdout[-3000:] + done.stderr[-3000:]


def files_of(content):
    terrain = content / 'terrain'
    return {str(path.relative_to(terrain)): path.read_bytes() for path in terrain.rglob('*') if path.is_file()}


def pixels(content, name):
    return np.asarray(Image.open(content / 'terrain/hills' / name))


def test_ground_opened_and_saved_unchanged_is_the_same_to_the_byte(content):
    before = files_of(content)
    times = {path: path.stat().st_mtime_ns for path in (content / 'terrain').rglob('*')}
    run('untouched', content)
    assert files_of(content) == before and len(before) == 15
    # Not written at all, so a watch cooks nothing.
    assert {path: path.stat().st_mtime_ns for path in (content / 'terrain').rglob('*')} == times


def test_an_edit_is_saved_to_its_cluster_and_shared_samples_to_every_file_that_has_them(content):
    before = files_of(content)
    old = {name: pixels(content, f'{name}.png') for name in CLUSTERS}
    paint = pixels(content, 'gravel/r0-c-1.png')
    run('edited', content)
    after = files_of(content)
    assert {name for name in after if after[name] != before.get(name)} == {
        *(f'hills/{name}.png' for name in CLUSTERS), 'hills/gravel/r0-c-1.png'}
    changed = {name: pixels(content, f'{name}.png').astype(int) - old[name] for name in CLUSTERS}
    assert {name: {(int(row), int(column)): int(by[row, column]) for row, column in np.argwhere(by)}
            for name, by in changed.items()} == {
        'r0-c-1': {(0, 256): 250, (0, 10): 250, (20, 256): 250, (100, 100): 250},
        'r-1-c-1': {(256, 256): 250, (256, 10): 250},
        'r0-c0': {(0, 0): 250, (20, 0): 250},
        'r-1-c0': {(256, 0): 250},
    }
    painted = pixels(content, 'gravel/r0-c-1.png')
    assert painted[3, 500] == 77 and np.count_nonzero(painted != paint) == 1
    # As the cook takes them (ReadHeights, ReadPaint): grey, of 16 bits and of 8. PNG's bit depth and colour type.
    assert after['hills/r0-c0.png'][24:26] == bytes([16, 0])
    assert after['hills/gravel/r0-c-1.png'][24:26] == bytes([8, 0])


def test_the_ground_stands_where_the_game_has_it(content):
    run('places', content)


def test_a_save_that_fails_leaves_every_file_and_the_paint(content):
    before = files_of(content)
    run('failed', content)
    assert files_of(content) == before


def test_what_would_lose_work_is_refused(content):
    run('refused', content)


def test_the_panel_offers_what_there_is(content):
    run('panel', content)


def test_a_material_is_added_and_paint_taken_away(content):
    before = (content / 'terrain/hills.terrain.yaml').read_text()
    run('material', content)
    after = (content / 'terrain/hills.terrain.yaml').read_text()
    assert after == before.replace('[24, 31]', '[20, 31]') + '  - material: tarmac\n'
    assert pixels(content, 'tarmac/r0-c-1.png')[100, 50] == 255
    # A cluster with none has no file.
    assert not (content / 'terrain/hills/dirt/r0-c-1.png').exists()
    assert [path.name for path in (content / 'terrain/hills/tarmac').iterdir()] == ['r0-c-1.png']


def test_a_blend_file_keeps_the_paint(content):
    before = files_of(content)
    run('blend_file', content)
    assert files_of(content) == before


def test_a_save_is_copied_for_the_running_game(content):
    live = content.with_name('content-live')
    shutil.copytree(content, live)
    # Behind the source, as a build's copy is once a file has been edited.
    (live / 'terrain/hills/r0-c0.png').write_bytes(b'old')
    run('live', content)
    assert pixels(live, 'gravel/r0-c-1.png')[3, 500] == 77
    copied = files_of(live)
    copied['hills/gravel/r0-c-1.png'] = files_of(content)['hills/gravel/r0-c-1.png']
    assert copied == files_of(content) and 'hills/dirt/r0-c-1.png' not in copied


def test_the_terrain_and_every_ground_material_are_read_as_yaml_has_them(content, tmp_path):
    braces = tmp_path / 'braces.yaml'
    braces.write_text('version: 1\nmaterials:\n- {material: grass, surface: "grass"}  # under all\n'
                      '- {material: rock, slope: [24, 31], height: [-4, 5.5]}\nerror: 0.02\n')
    paths = [str(braces), str(content / 'terrain/hills.terrain.yaml')]
    for root in (content, LIBRARY):
        for folder, _, names in os.walk(os.path.join(root, 'materials')):
            if root == content or folder.endswith('ground'):
                paths += [os.path.join(folder, name) for name in names]
    expected = tmp_path / 'expected.json'
    expected.write_text(json.dumps({path: yaml.safe_load(open(path, encoding='utf-8')) for path in paths}))
    assert len(paths) > 10
    run('yaml', content, GROUND_EXPECTED=str(expected))


@pytest.mark.skipif(shutil.which('ktx') is None, reason='no ktx')
def test_its_materials_textures_are_read(content):
    run('textures', content, GROUND_KTX='')
