"""The ground add-on over a copy of the ground sample's hills, in Blender with no window: python3 -m pytest on this
file. Each case is a function here that Blender runs by its name, and what it left on the disk is judged outside."""
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.join(HERE, '..', '..', 'samples', 'ground', 'assets')
LIBRARY = os.path.join(HERE, '..', '..', 'test', 'content')
ROADS = os.path.join(HERE, '..', 'cook', 'tests', 'data', 'road')
BRIDGE = 'defs/roads/hills/bridge.yaml'
TUNNEL = 'defs/roads/hills/tunnel.yaml'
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
        for plant in ('fern', 'poppy'):
            assert bpy.ops.ground.paint_plants(plant=plant) == {'FINISHED'}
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
    assert bpy.ops.ground.add_material(material='concrete') == {'FINISHED'}
    # A road is painted in it, and the dirt here taken away.
    set_texel(mask_of(obj, 'concrete'), 100, 50, 255)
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


def blender_plants(content):
    bpy, ground, obj = start(content)
    data = obj.jettison_ground
    picked = lambda: bpy.context.tool_settings.image_paint.canvas
    tint = lambda: [obj.data.materials[0].node_tree.nodes[ground.PLANTS].image,
                    round(obj.data.materials[0].node_tree.nodes['unpainted'].outputs[0].default_value * 255)]
    refused(lambda: bpy.ops.ground.paint_plants(plant='nettle'), 'no kind of plant nettle')
    assert len(data.plants) == 0

    # Grass grows by itself, so its paint is the grey that leaves it so, and no file until something is painted.
    assert bpy.ops.ground.paint_plants(plant='grass') == {'FINISHED'}
    grass = data.plants['grass'].mask
    assert picked() == grass and tint() == [grass, 128] and (ground.paint_of(grass) == 128).all()
    assert all(each.jettison_ground.plants['grass'].mask.size[0] < grass.size[0]
               for each in bpy.data.collections[ground.COLLECTION].objects if each != obj)
    assert ground.save_cluster(obj) == ({}, [])
    set_texel(grass, 3, 500, 255)
    set_texel(grass, 4, 500, 0)

    # Moss does not, and the terrain does not have it yet.
    assert bpy.ops.ground.paint_plants(plant='moss') == {'FINISHED'}
    moss = data.plants['moss'].mask
    assert picked() == moss and tint() == [moss, 0] and not ground.paint_of(moss).any()
    assert [os.path.basename(path) for path in ground.changed_files(obj, [])] == ['r0-c-1.png']
    set_texel(moss, 9, 7, 200)
    files, notes = ground.save_cluster(obj)
    assert len(files) == 3 and notes == [] and ground.save_cluster(obj) == ({}, [])
    assert bpy.ops.ground.paint(material='gravel') == {'FINISHED'}
    assert picked() == mask_of(obj, 'gravel') and tint() == [None, 0]

    # Opened again it is as it was saved, and painted back to what grows by itself it has no file.
    assert bpy.ops.ground.open(filepath=data.path, row=0, column=-1) == {'FINISHED'}
    obj = ground.ground_object()
    assert bpy.ops.ground.paint_plants(plant='grass') == {'FINISHED'}
    grass = obj.jettison_ground.plants['grass'].mask
    paint = ground.paint_of(grass)
    assert (paint[3, 500], paint[4, 500], paint[5, 500]) == (255, 0, 128)
    for row in (3, 4):
        set_texel(grass, row, 500, 128)
    files, _ = ground.save_cluster(obj)
    assert list(files.values()) == [None]


def from_above(content, x, z, side):
    # The ground round a place, by rows from the north: a picture straight down, a pixel a square.
    import bpy
    import numpy
    scene = bpy.context.scene
    camera = bpy.data.objects.new('above', bpy.data.cameras.new('above'))
    scene.collection.objects.link(camera)
    camera.data.type, camera.data.ortho_scale, camera.data.clip_end = 'ORTHO', side, 500.0
    camera.location = (x, -z, 200.0)
    scene.camera, scene.render.engine, scene.render.film_transparent = camera, 'CYCLES', True
    scene.render.resolution_x = scene.render.resolution_y = side
    scene.render.image_settings.color_mode, scene.render.filepath = 'RGBA', os.path.join(content, '..', 'above.png')
    scene.cycles.samples, scene.cycles.use_denoising = 1, False
    scene.cycles.pixel_filter_type, scene.cycles.device = 'BOX', 'CPU'
    for name in ('Jettison roads', 'Jettison landforms'):
        bpy.data.collections[name].hide_render = True
    bpy.ops.render.render(write_still=True)
    image = bpy.data.images.load(scene.render.filepath)
    pixels = numpy.array(image.pixels).reshape(side, side, 4)[::-1]
    bpy.data.images.remove(image)
    bpy.data.objects.remove(camera)
    return pixels


def seen_from_above(content, x, z, side):
    # Which squares of it are there to be seen.
    return from_above(content, x, z, side)[..., 3] > 0.5


def blender_holes(content):
    import numpy
    bpy, ground, obj = start(content)
    data = obj.jettison_ground
    mask = data.holes.mask
    marks = ground.paint_of(mask) > 0
    # The cave's, a mark a square; and the cave itself stands over it, seen and not to be picked.
    assert tuple(mask.size) == (256, 256) and marks.any() and ground.save_cluster(obj) == ({}, [])
    row, column = (int(middle) for middle in numpy.argwhere(marks).mean(0))
    landforms = bpy.data.collections['Jettison landforms'].objects
    shapes = len(landforms)
    assert shapes >= 3 and all(each.hide_select for each in landforms)
    assert not any(each.name.startswith('collision-') for each in bpy.data.objects)
    assert any(abs(each.matrix_world.translation.x + 165) < 0.01 and abs(each.matrix_world.translation.y + 25) < 0.01
               for each in landforms)

    # The ground is gone from every square with a corner that has four marks round it, as soon as they are painted.
    def is_cut():
        marks = ground.paint_of(mask) > 0
        corners = numpy.pad(marks[:-1, :-1] & marks[1:, :-1] & marks[:-1, 1:] & marks[1:, 1:], 1)
        return corners[:-1, :-1] | corners[1:, :-1] | corners[:-1, 1:] | corners[1:, 1:]

    assert bpy.ops.ground.paint_holes() == {'FINISHED'}
    assert bpy.context.tool_settings.image_paint.canvas == mask and bpy.context.mode == 'PAINT_TEXTURE'
    top, left = row - 16, column - 16
    for texel in ((top + 2, left + 2), (top + 2, left + 3), (top + 3, left + 2), (top + 3, left + 3), (top + 8, left + 2)):
        assert not marks[texel]
        set_texel(mask, *texel, 255)
    mask.update()
    cut = is_cut()[top:top + 32, left:left + 32]
    assert cut[1:5, 1:5].sum() == 4 and not cut[7:10, 1:4].any() and not cut.all()
    seen = seen_from_above(content, left + 16 - 256, top + 16, 32)
    assert (seen == ~cut).all(), numpy.argwhere(seen == cut)

    # Saved it is a file of a texel a square, and with none marked there is no file.
    (path, saved), = ground.save_cluster(obj)[0].items()
    assert path.endswith(os.path.join('holes', 'r0-c-1.png')) and saved.shape == (256, 256)
    assert bpy.ops.ground.open(filepath=data.path, row=0, column=-1) == {'FINISHED'}
    obj = ground.ground_object()
    mask = obj.jettison_ground.holes.mask
    assert (ground.paint_of(mask) == saved).all()
    assert len(bpy.data.collections['Jettison landforms'].objects) == shapes
    for texel in numpy.argwhere(saved):
        set_texel(mask, *texel, 0)
    assert list(ground.save_cluster(obj)[0].values()) == [None]


def blender_tunnel(content):
    import numpy
    bpy, ground, obj = start(content)
    curve, = (each for each in ground.road_objects() if each.jettison_road.file == 'tunnel')

    def marks():
        return [(node['bridge'], node['tunnel']) for node in ground.road_of(curve)['nodes']]

    was = marks()
    assert was == [('', ''), ('', 'concrete'), ('', 'concrete'), ('', ''), ('', '')]
    assert obj.jettison_ground.roads_wrong == '' and ground.save_cluster(obj) == ({}, [])
    # Over it the hill is as it was, and its mouth, at z 38, is cut open and has its lining and its wall to be seen.
    over = shown(obj)
    assert abs(over[2:34, 134:158]).max() == 0.0 and abs(over[40, 146]) > 0.5
    seen = seen_from_above(content, -110, 32, 32)
    # The samples in the last square and a half of the mouth's three, z 36, and the squares they are a corner of.
    assert not seen[19:21, 11:21].any() and seen[21:].all() and seen[:18].all() and seen[:, :8].all()
    built, = (each for each in bpy.data.collections['Jettison roads'].objects if each.type == 'MESH')
    points = numpy.array([corner.co for corner in built.data.vertices])
    lining = points[(points[:, 1] < -5.0) & (points[:, 1] > -20.0) & (points[:, 0] < -100.0)]
    assert abs(lining[:, 2].max() - (-1.6 + 4.4 + 0.03)) < 0.02
    # The wall over the mouth follows the hill, which falls to the east: its top is a parapet over it at each corner.
    top = {}
    for x, y, z in points[(points[:, 1] < -33.0) & (points[:, 1] > -38.5) & (abs(points[:, 0] + 110.0) > 6.0)]:
        top[x > -110.0, y > -35.5] = max(top.get((x > -110.0, y > -35.5), (-9.0,)), (z, x, y))
    assert len(top) == 4
    for (_, is_back), (z, x, y) in top.items():
        own = obj.data.vertices[round(-y) * 257 + round(x + 256.0)].co.z
        assert 0.4 < z - own < (0.9 if is_back else 1.5), (x, y, z, own)
    assert top[False, True][0] > top[True, True][0] + 2.0

    # A stretch has a tunnel or a bridge, not both, and is marked with it as with the other.
    bpy.ops.ground.road(name=curve.name)
    for index, point in enumerate(curve.data.splines[0].bezier_points):
        point.select_control_point = point.select_left_handle = point.select_right_handle = index in (1, 2, 3)
    assert bpy.ops.ground.mark(key='bridge', name='concrete') == {'FINISHED'}
    assert marks()[:4] == [('', ''), ('concrete', ''), ('concrete', ''), ('', '')]
    assert bpy.ops.ground.mark(key='tunnel', name='concrete') == {'FINISHED'} and marks() == was
    assert ground.changed_files(obj, []) == {}
    assert bpy.ops.ground.mark(key='tunnel', name='concrete') == {'FINISHED'} and marks()[1] == ('', '')
    # With none the road is in a cutting through the hill.
    curve.data.update_tag()
    assert abs(shown(obj)[2:34, 134:158]).max() > 1.0
    assert bpy.ops.ground.save() == {'FINISHED'}
    assert 'tunnel:' not in open(os.path.join(content, TUNNEL), encoding='utf-8').read()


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

    column = row = grid_flow = nested

    def separator(self):
        pass

    def label(self, text='', icon='NONE'):
        self.known('label', icon)
        self.drawn.append(text)

    def prop(self, data, name, text=None):
        self.drawn.append(text or data.bl_rna.properties[name].name)

    def prop_search(self, data, name, where, choices):
        assert choices in where.bl_rna.properties
        self.prop(data, name)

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


def blender_shown(content):
    import time
    bpy, ground, obj = start(content)
    said = os.path.join(content, '..', 'said')

    def ran(count):
        for _ in range(100):
            lines = open(said).read().split('\n')[:-1] if os.path.exists(said) else []
            if len(lines) >= count:
                break
            time.sleep(0.1)
        return sorted(lines)

    assert bpy.ops.ground.show() == {'FINISHED'}
    assert ran(3) == ['cook', 'cook --watch', 'game']
    assert ground.preferences().live.endswith('build/clang-debug/source/samples/ground/assets-source')
    assert ground.follow_game() == 1.0 and len(ground.running) == 2
    # What is saved from now on goes there too.
    set_texel(mask_of(obj, 'gravel'), 3, 500, 77)
    assert bpy.ops.ground.save() == {'FINISHED'}
    # A game closed by hand takes the cook with it.
    game, cook = ground.running
    game.terminate()
    game.wait()
    assert ground.follow_game() is None and cook.poll() is not None and not ground.running
    assert 'stopped by itself' in ground.stopped[0]
    # And the button closes both.
    bpy.ops.ground.show()
    game, cook = ground.running
    assert not ground.stopped
    assert bpy.ops.ground.show() == {'FINISHED'}
    assert game.poll() is not None and cook.poll() is not None and not ground.running
    open(os.path.join(content, '..', 'broken'), 'w').close()
    refused(bpy.ops.ground.show, 'could not be cooked: [error] no good')
    assert not ground.running


def blender_over(content):
    import numpy
    bpy, ground, obj = start(content)
    path = obj.jettison_ground.path
    folder = os.path.join(path[:-len('.terrain.yaml')], 'over')
    paint = bpy.context.tool_settings.image_paint

    def reopened():
        assert bpy.ops.ground.open(filepath=path, row=0, column=-1, discard=True) == {'FINISHED'}
        data = ground.ground_object().jettison_ground
        return data, data.over.mask and ground.texels_of(data.over.mask)

    def set_colour(image, row, column, colour):
        at = ((image.size[1] - 1 - row) * image.size[0] + column) * 4
        image.pixels[at:at + 4] = [value / 255 for value in colour]

    # There is none till it is first painted, and nothing to save till something is.
    assert obj.jettison_ground.over.mask is None
    assert bpy.ops.ground.paint_over() == {'FINISHED'}
    mask = obj.jettison_ground.over.mask
    assert paint.canvas == mask and tuple(mask.size) == (1024, 1024) and paint.brush.blend == 'MIX'
    assert ground.save_cluster(obj) == ({}, [])
    set_colour(mask, 10, 1000, (120, 90, 30, 200))
    file = os.path.join(folder, 'clusters', 'r0-c-1-color.png')
    assert list(ground.save_cluster(obj)[0]) == [file] and ground.save_cluster(obj) == ({}, [])
    data, texels = reopened()
    assert tuple(texels[10, 1000]) == (120, 90, 30, 200) and (texels[..., 3] > 0).sum() == 1
    # Its brush keeps its colour while a material is painted, and takes away by a button.
    assert bpy.ops.ground.paint_over() == {'FINISHED'}
    paint.unified_paint_settings.color = (0.25, 0.5, 0.75)
    assert bpy.ops.ground.paint(material='gravel') == {'FINISHED'}
    assert tuple(paint.unified_paint_settings.color) == (1, 1, 1)
    assert bpy.ops.ground.paint_over(is_back=True) == {'FINISHED'} and paint.brush.blend == 'ERASE_ALPHA'
    assert tuple(paint.unified_paint_settings.color) == (0.25, 0.5, 0.75)
    assert bpy.ops.ground.paint_plants(plant='grass') == {'FINISHED'} and paint.brush.blend == 'MIX'
    set_colour(data.over.mask, 10, 1000, (120, 90, 30, 0))
    assert ground.save_cluster(ground.ground_object())[0] == {file: None}

    # Over a coarser map, which stays under what is painted; and on a tile's own, where there is one.
    whole = numpy.zeros((64, 64, 3), numpy.uint8)
    whole[:] = (150, 120, 60)
    whole[:, 32:] = 255
    ground.write_all({os.path.join(folder, 'whole-color.png'): whole})
    data, texels = reopened()
    assert texels is None and tuple(data.under.size) == (32, 32)
    assert (ground.texels_of(data.under) == (150, 120, 60, 255)).all()
    tile = numpy.random.default_rng(1).integers(0, 256, (300, 300, 4), numpy.uint8)
    ground.write_all({os.path.join(folder, 'tiles', 'r0-c-1-color.png'): tile, file: numpy.uint8(tile[:7, :7])})
    data, texels = reopened()
    is_there = tile[..., 3] > 0
    assert (texels[is_there] == tile[is_there]).all() and ground.save_cluster(ground.ground_object()) == ({}, [])
    set_colour(data.over.mask, 0, 0, (1, 2, 3, 4))
    assert [os.path.relpath(each, folder) for each in ground.save_cluster(ground.ground_object())[0]] == [
        os.path.join('tiles', 'r0-c-1-color.png')]
    ground.write_all({os.path.join(folder, 'tiles', 'r0-c-1-color.png'): None, file: None})

    # Drawn: the materials are made the map's colour where it covers them, and the ground faces as the normals say.
    ways = numpy.zeros((64, 64, 3), numpy.uint8)
    ways[:] = (128 + 76, 128, 128 + 102)
    ground.write_all({os.path.join(folder, 'whole-normal.png'): ways})

    def drawn(name):
        reopened()
        group = bpy.data.node_groups[ground.COLLECTION]
        surface = next(node for node in group.nodes if node.type == 'BSDF_PRINCIPLED')
        out = next(node for node in group.nodes if node.type == 'GROUP_OUTPUT')
        group.links.new(surface.inputs[name].links[0].from_socket, out.inputs[0])
        bpy.context.scene.view_settings.view_transform = 'Raw'
        # Cycles takes the paint of no plant to be white, where the view has it black: then white is unpainted.
        ground.ground_object().data.materials[0].node_tree.nodes['unpainted'].outputs[0].default_value = 1.0
        return numpy.median(from_above(content, -60, 200, 32)[..., :3], (0, 1))

    colour = ground.to_linear(numpy.array([150, 120, 60]) / 255)
    assert abs(drawn('Base Color') - colour).max() < 0.02, drawn('Base Color')
    assert abs(drawn('Normal') - (0.6, 0.0, 0.8)).max() < 0.02, drawn('Normal')
    ground.write_all({os.path.join(folder, 'whole-color.png'): None})
    assert abs(drawn('Base Color') - colour).max() > 0.05

    # One picked for the cluster that is open, whatever it is called.
    picked = os.path.join(content, '..', 'picked_x7_y3.png')
    ground.write_all({picked: whole})
    assert bpy.ops.ground.import_tiles(filepath=picked, terrain=path, what='color', over='open') == {'FINISHED'}
    assert os.listdir(os.path.join(folder, 'clusters')) == ['r0-c-1-color.png']
    assert (ground.texels_of(ground.ground_object().jettison_ground.over.mask)[..., :3] == whole).all()
    # What cannot be read is said, and is not painted over.
    ground.write_all({file: b'no picture'})
    data, _ = reopened()
    assert 'r0-c-1-color.png' in data.unread
    refused(bpy.ops.ground.paint_over, 'r0-c-1-color.png')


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
    assert draw(ground, 'GROUND_PT_ground')[:14] == [
        ('Open Ground', False), ('Import Tiles', False), ('Save Ground', False), ('Show in Game', False), 'hills, r0-c-1',
        '', ('r-1-c-1', False), ('r-1-c0', False), '', ('r0-c-1', True), ('r0-c0', False), '', '', '']
    assert drawn[14:24] == [
        ('Sculpt', False), 'Paint, the last over the others', ('grass', False), ('dirt (slope 17 to 24)', False),
        ('rock (slope 24 to 31)', False), ('ground-proving', False), ('gravel', True), ('tarmac', False),
        ('sand', False), ('dead-earth', False)]
    plants = sorted(name[:-len('.yaml')] for name in os.listdir(os.path.join(content, 'defs', 'plants')))
    assert drawn[24:26] == [('Add Material', False), 'Plants']
    after = 26 + len(plants)
    assert drawn[26:after + 1] == [*((name, False) for name in plants), ('Holes', False)]
    # What could not be read is said.
    assert drawn[after + 1] == ('Colour', False)
    assert len(drawn) == after + 11 and 'no-ktx' in drawn[after + 2]
    bpy.ops.ground.paint_holes()
    assert draw(ground, 'GROUND_PT_ground')[after] == ('Holes', True)
    bpy.ops.ground.paint_over()
    assert draw(ground, 'GROUND_PT_ground')[after + 1:after + 4] == [
        ('Colour', True), 'Color', ('Take Away', False)]
    bpy.ops.ground.paint_plants(plant='grass')
    grass = 26 + plants.index('grass')
    assert draw(ground, 'GROUND_PT_ground')[grass:grass + 2] == [('grass', True), ('As It Grows', False)]
    bpy.ops.ground.paint(material='gravel')
    assert draw(ground, 'GROUND_PT_roads') == [('New Road', False), ('ring', False), 'Show Roads']
    bpy.ops.ground.road(name=ground.road_objects()[0].name)
    assert draw(ground, 'GROUND_PT_roads') == [
        ('New Road', False), ('ring', True), 'Selected nodes', 'Width', 'Bank', 'Shoulder', ('Set on Ground', False),
        'Select two nodes for a bridge, a tunnel or posts', 'The whole road', 'Name', 'Material', 'Shoulder', 'Lines', 'Repeat',
        'Steepest', 'Most Bank', 'Ring', 'Show Roads']
    for point in road_points(ground)[:2]:
        point.select_control_point = True
    bpy.ops.ground.mark(key='left', name='posts')
    assert draw(ground, 'GROUND_PT_roads')[7:16] == [
        'Between the selected nodes', ('concrete, bridge', False), ('concrete, tunnel', False), ('barrier, left', False), ('barrier, right', False),
        ('kerb, left', False), ('kerb, right', False), ('posts, left', True), ('posts, right', False)]
    assert draw(ground, 'GROUND_PT_folders') == ['Library', 'Live', 'ktx']
    ground.close_cluster()
    assert draw(ground, 'GROUND_PT_ground') == [('Open Ground', False), ('Import Tiles', False)]
    # As a button of the map does, and the save's.
    path = os.path.join(content, 'terrain', 'hills.terrain.yaml')
    bpy.ops.ground.open(filepath=path, row=0, column=0)
    assert bpy.ops.ground.open('INVOKE_DEFAULT', filepath=path, row=0, column=-1, is_move=True) == {'FINISHED'}
    assert ground.ground_object().name == 'ground r0-c-1'
    assert bpy.ops.ground.save('INVOKE_DEFAULT') == {'FINISHED'}
    asked = bpy.types.WindowManager.bl_rna.functions['invoke_confirm'].parameters
    assert {'title', 'message', 'confirm_text', 'icon'} <= set(asked.keys())


def shown(obj):
    # The ground as it is drawn, roads and all, less its own height, in metres, by its rows.
    import bpy
    import numpy
    bpy.context.view_layer.update()
    heights = []
    for mesh in (obj.evaluated_get(bpy.context.evaluated_depsgraph_get()).data, obj.data):
        points = numpy.empty(len(mesh.vertices) * 3, numpy.float32)
        mesh.vertices.foreach_get('co', points)
        heights.append(points[2::3].reshape(257, 257))
    return heights[0] - heights[1]


def road_points(ground):
    return ground.road_objects()[0].data.splines[0].bezier_points


def blender_road_formula(_):
    # Of the roads the cook's suite has, the same numbers.
    import numpy
    sys.path.insert(0, os.path.join(HERE, 'addons'))
    import jettison_ground as ground
    for names, places in ((('bend', 'cross'), 'places.txt'), (('ring',), 'ring-places.txt'),
                          (('tunnel',), 'tunnel-places.txt')):
        roads = [ground.read_road(os.path.join(ROADS, f'{name}.yaml')) for name in names]
        table = numpy.loadtxt(os.path.join(ROADS, places))
        along_x, along_z = numpy.unique(table[:, 0]), numpy.unique(table[:, 1])
        found = ground.laid_over(roads, along_x, along_z, 2.0)
        at = numpy.searchsorted(along_z, table[:, 1]) * len(along_x) + numpy.searchsorted(along_x, table[:, 0])
        share, height, cut = found['road'][at].T
        own = table[:, 2]
        strip = found['strip road-strip'][at]
        strip[strip[:, 2] <= 0.0] = (0.0, 0.0, -1.0)
        ours = numpy.column_stack((
            own + (height - own) * share, numpy.clip(found['road tarmac'][at], 0.0, 1.0),
            numpy.clip(found['shoulder gravel'][at], 0.0, 1.0), strip))
        assert len(table) > 250 and numpy.abs(ours - table[:, 3:9]).max() < 0.001
        assert (cut == (table[:, 9] if names == ('tunnel',) else 0.0)).all()


def blender_road(content):
    bpy, ground, obj = start(content, (0, 0))
    path = os.path.join(content, 'defs', 'roads', 'hills', 'ring.yaml')
    assert obj.jettison_ground.roads_wrong == ''
    # The node over the dip: the road is at its height, and the ground is left as it was a way off.
    raised = shown(obj)
    points = road_points(ground)
    x, y, z = points[2].co
    row, column = round(-y), round(x)
    own = obj.data.vertices[row * 257 + column].co.z
    assert abs(raised[row, column] - (z - own)) < 0.002 and raised[row, column] > 3.0
    assert abs(raised[200, 30]) == 0.0
    # Dragged as a hand drags it, it is shown at once, and put back it is what it was.
    bpy.ops.ground.road(name=ground.road_objects()[0].name)
    assert bpy.context.mode == 'EDIT_CURVE'
    points = road_points(ground)
    for point in points:
        point.select_control_point = False
    points[2].select_control_point = True
    road = bpy.context.active_object.jettison_road
    assert (road.width, road.slope) == (8.0, 12.0)
    points[2].co.z += 2.0
    bpy.context.active_object.data.update_tag()
    assert abs(shown(obj)[row, column] - raised[row, column] - 2.0) < 0.002
    points[2].co.z -= 2.0
    bpy.context.active_object.data.update_tag()
    assert (abs(shown(obj) - raised) < 1.0e-5).all()
    assert ground.changed_files(obj, []) == {}
    # Its values by the panel, of the selected node alone, and down on the ground.
    road.width, road.bank, road.slope = 10.0, -4.0, 6.0
    assert [round(point.radius * 2) for point in points][1:4] == [8, 10, 8]
    assert bpy.ops.ground.set_down() == {'FINISHED'}
    assert abs(points[2].co.z - own) < 0.01 and abs(shown(obj)[row, column]) < 0.02
    points[7].co.z += 9.0
    bpy.context.active_object.data.update_tag()
    shown(obj)
    assert 'degrees between nodes 7 and 8' in obj.jettison_ground.roads_wrong
    points[7].co.z -= 9.0
    (changed, text), = ground.changed_files(obj, []).items()
    assert changed == path and 'width: 10, bank: -4, shoulder: 6' in text and text.startswith('# The sample')
    assert bpy.ops.ground.save() == {'FINISHED'}
    assert ground.save_cluster(obj) == ({}, [])
    # Opened again it is the same road, its handles Blender's own to place.
    assert bpy.ops.ground.open(filepath=obj.jettison_ground.path, row=-1, column=0) == {'FINISHED'}
    assert ground.changed_files(ground.ground_object(), []) == {}
    assert {point.handle_left_type for point in road_points(ground)} == {'AUTO'}
    # A neighbour that is only seen has it too.
    south = next(each for each in bpy.data.objects if each.name.startswith('ground r0-c0'))
    assert south.modifiers and south.data.attributes['road'].data[(row // 2) * 129 + column // 2].vector[0] == 1.0


def blender_road_made(content):
    bpy, ground, obj = start(content)
    folder = os.path.join(content, 'defs', 'roads', 'hills')
    assert bpy.ops.ground.new_road() == {'FINISHED'} and bpy.context.mode == 'EDIT_CURVE'
    curve = bpy.context.active_object
    points = curve.data.splines[0].bezier_points
    assert [point.select_control_point for point in points] == [False, True]
    assert curve.jettison_road.file == 'road' and shown(obj).any()
    # Two of one name and one in two parts are refused, and nothing is written.
    curve.jettison_road.file = 'ring'
    refused(bpy.ops.ground.save, 'two roads are named ring')
    curve.jettison_road.file = 'The Road'
    refused(bpy.ops.ground.save, 'small letters')
    curve.jettison_road.file = 'spur'
    bpy.ops.object.mode_set(mode='OBJECT')
    more = curve.data.splines.new('BEZIER')
    refused(bpy.ops.ground.save, 'one Bezier curve')
    curve.data.splines.remove(more)
    with open(os.path.join(folder, 'other.yaml'), 'w') as file:
        file.write('version: 1\n')
    curve.jettison_road.file = 'other'
    refused(bpy.ops.ground.save, 'is there already')
    os.remove(os.path.join(folder, 'other.yaml'))
    curve.jettison_road.file = 'spur'
    # Of a material the terrain has not, which then joins its list.
    curve.jettison_road.shoulder = 'concrete'
    assert bpy.ops.ground.save() == {'FINISHED'}
    assert sorted(os.listdir(folder)) == ['ring.yaml', 'spur.yaml']
    assert 'shoulder: concrete' in open(os.path.join(folder, 'spur.yaml'), encoding='utf-8').read()
    # One taken away takes its file.
    bpy.data.objects.remove(ground.road_objects()[0])
    assert not shown(obj)[:, 250:].any()
    assert bpy.ops.ground.save() == {'FINISHED'}
    assert os.listdir(folder) == ['spur.yaml'] and ground.save_cluster(obj) == ({}, [])


def blender_bridge(content):
    bpy, ground, obj = start(content, (0, 0))
    curve, = (each for each in ground.road_objects() if each.jettison_road.file == 'bridge')
    points = curve.data.splines[0].bezier_points
    path = os.path.join(content, BRIDGE)

    def marks():
        return [(node['bridge'], node['left'], node['right']) for node in ground.road_of(curve)['nodes']]

    def select(*wanted):
        for index, point in enumerate(curve.data.splines[0].bezier_points):
            point.select_control_point = point.select_left_handle = point.select_right_handle = index in wanted

    # As its file has it, and the ground under it left alone, with the bridge and the posts to be seen.
    assert obj.jettison_ground.roads_wrong == '' and ground.changed_files(obj, []) == {}
    was = marks()
    assert was[:4] == [('', [], []), ('concrete', [], []), ('concrete', [], []), ('', ['barrier'], ['kerb', 'posts'])]
    assert abs(shown(obj)[80:110, 47]).max() == 0.0 and shown(obj)[98, 74] > 3.0
    built, = (each for each in bpy.data.collections['Jettison roads'].objects if each.type == 'MESH')
    deck = [corner.co for corner in built.data.vertices if abs(corner.co.x - 47.0) < 0.3]
    assert len(built.data.polygons) > 1000 and len(built.data.edges) > 1000
    assert abs(max(point.z for point in deck) - 2.1) < 0.02 and min(point.z for point in deck) < 0.2
    # A mark is of the stretches between the nodes selected, and goes as it came.
    bpy.ops.ground.road(name=curve.name)
    select(4, 5, 6)
    assert bpy.ops.ground.mark(key='bridge', name='concrete') == {'FINISHED'}
    assert [mark[0] for mark in marks()] == ['', 'concrete', 'concrete', '', 'concrete', 'concrete', '']
    assert marks()[4][1:] == was[4][1:] and abs(curve.jettison_road.bank - 4.0) < 1.0e-4
    curve.jettison_road.bank = 2.0
    assert marks()[4][0] == 'concrete' and [round(node['bank'], 3) for node in ground.road_of(curve)['nodes']][4:] == [2, 2, 2]
    curve.jettison_road.bank = 0.0
    points = curve.data.splines[0].bezier_points
    select(4)
    curve.jettison_road.bank = 4.0
    refused(lambda: bpy.ops.ground.mark(key='bridge', name='concrete'), 'two nodes')
    select(4, 5, 6)
    refused(lambda: bpy.ops.ground.mark(key='bridge', name='none'), 'there is no bridge none')
    assert bpy.ops.ground.mark(key='bridge', name='concrete') == {'FINISHED'}
    assert marks() == was and ground.changed_files(obj, []) == {}
    # A node put between two has the marks of the one before it, and one taken away takes its own along.
    select(3, 4)
    assert bpy.ops.curve.subdivide() == {'FINISHED'}
    assert marks() == [*was[:4], was[3], *was[4:]]
    assert max(abs(node['bank']) for node in ground.road_of(curve)['nodes']) <= 4.0
    select(4)
    assert bpy.ops.curve.delete(type='VERT') == {'FINISHED'} and marks() == was
    # What it is marked with and is not there is said.
    os.remove(os.path.join(content, 'defs', 'roadside', 'kerb.yaml'))
    ground.show_again()
    assert 'road bridge: there is no defs/roadside/kerb.yaml' in obj.jettison_ground.roads_wrong
    # Closed, it is a ring in its file and when it is opened again.
    curve.jettison_road.closed = True
    assert curve.data.splines[0].use_cyclic_u
    bpy.context.active_object.data.update_tag()
    assert shown(obj)[60, 40:44].any()
    assert bpy.ops.ground.save() == {'FINISHED'} and 'closed: true' in open(path, encoding='utf-8').read()
    assert ground.save_cluster(obj) == ({}, [])
    assert bpy.ops.ground.open(filepath=obj.jettison_ground.path, row=0, column=0) == {'FINISHED'}
    curve, = (each for each in ground.road_objects() if each.jettison_road.file == 'bridge')
    assert curve.jettison_road.closed and ground.changed_files(ground.ground_object(), []) == {}
    assert {point.handle_left_type for point in curve.data.splines[0].bezier_points} == {'AUTO'}
    # A bridge from its last node to its first, but not all the way round.
    bpy.ops.ground.road(name=curve.name)
    select(0, 6)
    assert bpy.ops.ground.mark(key='bridge', name='concrete') == {'FINISHED'} and marks()[6][0] == 'concrete'
    select(*range(7))
    assert bpy.ops.ground.mark(key='bridge', name='concrete') == {'FINISHED'}
    refused(bpy.ops.ground.save, 'cannot be a bridge all the way round')


def whole_heights(ground, terrain):
    import numpy
    return numpy.block([[terrain.read_heights((row, column))[:256 + (row == 0), :256 + (column == 0)]
                         for column in (-1, 0)] for row in (-1, 0)])


def export_tiles(ground, folder, name, whole, squares, grows_north=True, is_turned=False):
    import numpy
    # As another program would write it, each tile with the samples along its edges, by a name given its x and its y.
    count = (len(whole) - 1) // squares
    for row in range(count):
        for column in range(count):
            tile = whole[row * squares:(row + 1) * squares + 1, column * squares:(column + 1) * squares + 1]
            tile = tile[::-1] if is_turned else tile
            path = os.path.join(folder, name(column, count - 1 - row if grows_north else row))
            os.makedirs(folder, exist_ok=True)
            if path.endswith('.r16'):
                tile.astype('<u2').tofile(path)
            elif path.endswith('.tif'):
                import OpenImageIO as oiio
                out = oiio.ImageOutput.create(path)
                assert out.open(path, oiio.ImageSpec(len(tile), len(tile), 1, 'uint16'))
                assert out.write_image(numpy.ascontiguousarray(tile[..., None])) and out.close()
            else:
                ground.write_png(path, tile)
    return path


def blender_import_heights(content):
    import numpy
    bpy, ground, obj = start(content)
    terrain = ground.Terrain(obj.jettison_ground.path)
    whole = whole_heights(ground, terrain)
    exports = os.path.join(content, '..', 'exports')
    for index, (name, grows_north, is_turned) in enumerate((
            (lambda x, y: f'hills_x{x}_y{y}.png', True, False),
            (lambda x, y: f'hills_x{x + 1}_y{y + 1}.r16', True, True),
            (lambda x, y: f'hills_x{x:03}_y{y:03}.tif', False, True),
            (lambda x, y: f'Height_y{y}_x{x}.png', False, False))):
        path = export_tiles(ground, os.path.join(exports, str(index)), name, whole, 256, grows_north, is_turned)
        ground.write_all({terrain.heights_file(place): numpy.zeros((257, 257), numpy.uint16)
                          for place in terrain.clusters()})
        assert bpy.ops.ground.import_tiles(
            filepath=path, terrain=terrain.path, what='heights', grows_north=grows_north, discard=True) == {'FINISHED'}
        assert (whole_heights(ground, terrain) == whole).all(), index
        # What is open is the ground as it now is.
        assert ground.save_cluster(ground.ground_object()) == ({}, [])

    # Of 256 a side, the first and the last on the edges: near the ground there was, and the same on every join.
    stretched = os.path.join(exports, 'stretched')
    for row in (0, 1):
        for column in (0, 1):
            tile = whole[row * 256:row * 256 + 257, column * 256:column * 256 + 257, None] / numpy.float32(65535)
            ground.write_all({os.path.join(stretched, f'a_x{column}_y{1 - row}.png'): numpy.round(
                ground.sampled(tile, (256, 256), True, True)[..., 0] * 65535).astype(numpy.uint16)})
    assert ground.Export(terrain, os.path.join(stretched, 'a_x0_y0.png'), True, False, True).is_shared
    assert bpy.ops.ground.import_tiles(
        filepath=os.path.join(stretched, 'a_x0_y0.png'), terrain=terrain.path, what='heights') == {'FINISHED'}
    corner = [terrain.read_heights(place)[at] for place, at in (
        ((-1, -1), (-1, -1)), ((-1, 0), (-1, 0)), ((0, -1), (0, -1)), ((0, 0), (0, 0)))]
    assert len(set(corner)) == 1
    assert (terrain.read_heights((0, -1))[:, -1] == terrain.read_heights((0, 0))[:, 0]).all()
    off = numpy.abs(whole_heights(ground, terrain).astype(int) - whole)
    assert off.max() < 200 and off.mean() < 10

    # One alone keeps to the ground beside it, and one picture of it all is cut into its clusters.
    single = os.path.join(exports, 'single', 'a_x0_y0.png')
    ground.write_all({single: numpy.full((257, 257), 20000, numpy.uint16)})
    before = terrain.read_heights((0, 0))
    assert bpy.ops.ground.import_tiles(filepath=single, terrain=terrain.path, what='heights') == {'FINISHED'}
    assert terrain.read_heights((0, -1))[100, 100] == 20000 and (terrain.read_heights((0, 0)) == before).all()
    assert (terrain.read_heights((0, -1))[:, -1] == before[:, 0]).all()
    ground.write_all({os.path.join(exports, 'all.png'): whole})
    assert bpy.ops.ground.import_tiles(
        filepath=os.path.join(exports, 'all.png'), terrain=terrain.path, what='heights') == {'FINISHED'}
    assert (whole_heights(ground, terrain) == whole).all()

    # Tiles smaller than a cluster, into ground that has no heights yet.
    text = open(terrain.path, encoding='utf-8').read()
    fresh = os.path.join(content, 'terrain', 'fresh.terrain.yaml')
    ground.write_all({fresh: text.replace('squares: 256', 'squares: 128').replace('tiles: 1', 'tiles: 2')})
    path = export_tiles(ground, os.path.join(exports, 'small'), lambda x, y: f'b_x{x}_y{y}.png', whole, 128)
    assert bpy.ops.ground.import_tiles(filepath=path, terrain=fresh, what='heights', over='tile') == {'FINISHED'}
    assert ground.Terrain(fresh).clusters() == [(-1, -1), (-1, 0), (0, -1), (0, 0)]
    assert (whole_heights(ground, ground.Terrain(fresh)) == whole).all()
    os.remove(path)
    refused(lambda: bpy.ops.ground.import_tiles(filepath=path.replace('x3_y0', 'x0_y0'), terrain=fresh, what='heights'),
            'there is no tile for a part of the cluster r0-c0')


def blender_import_paint(content):
    import numpy
    bpy, ground, obj = start(content)
    terrain = ground.Terrain(obj.jettison_ground.path)
    folder = os.path.join(content, '..', 'exports')
    # Of 1024 texels a cluster where the paint has 512: the mean of four. The south-east one is bare.
    fine = numpy.zeros((2048, 2048), numpy.uint8)
    fine[200:1500, 300:900] = 200
    fine[1000, 1000] = 255
    for row in (0, 1):
        for column in (0, 1):
            ground.write_all({os.path.join(folder, f'flow_x{column}_y{1 - row}.png'):
                              fine[row * 1024:(row + 1) * 1024, column * 1024:(column + 1) * 1024]})
    path = os.path.join(folder, 'flow_x0_y0.png')
    refused(lambda: bpy.ops.ground.import_tiles(filepath=path, terrain=terrain.path, what='paint'), 'of which material')
    assert bpy.ops.ground.import_tiles(
        filepath=path, terrain=terrain.path, what='paint', material='gravel') == {'FINISHED'}
    assert terrain.read_paint('gravel', (-1, -1))[100, 150] == 200 and terrain.read_paint('gravel', (-1, -1))[99, 150] == 0
    assert terrain.read_paint('gravel', (-1, -1))[500, 500] == 64
    assert not os.path.exists(terrain.paint_file('gravel', (0, 0)))


def blender_import_maps(content):
    import numpy
    bpy, ground, obj = start(content)
    terrain = ground.Terrain(obj.jettison_ground.path)
    folder = os.path.join(content, '..', 'exports')
    said = []
    ground.GroundOperator.tell = lambda self, notes: said.extend(note for note in notes if 'no-ktx' not in note)

    def take(name, tiles, what):
        for (row, column), tile in tiles.items():
            ground.write_all({os.path.join(folder, name, f'm_x{column}_y{1 - row}.png'): tile})
        said.clear()
        assert bpy.ops.ground.import_tiles(
            filepath=os.path.join(folder, name, 'm_x0_y0.png'), terrain=terrain.path, what=what) == {'FINISHED'}
        return ground.Terrain(terrain.path).over

    def quarters(whole, side, is_shared):
        return {(row, column): whole[row * (side - is_shared):][:side, column * (side - is_shared):][:, :side]
                for row in (0, 1) for column in (0, 1)}

    # The pictures as they are, and how their edges meet.
    random = numpy.random.default_rng(1)
    coarse = random.integers(40, 200, (9, 9, 4)) / numpy.float32(255)
    colours = numpy.round(ground.sampled(coarse, (1024, 1024), True, True) * 255).astype(numpy.uint8)
    apart = quarters(colours, 512, False)
    assert take('apart', apart, 'color') == {'color': 1, 'normal': 1, 'green': 'up', 'edges': 'apart'} and not said
    for (row, column), tile in apart.items():
        written = os.path.join(terrain.folder, 'over', 'clusters', f'r{row - 1}-c{column - 1}-color.png')
        with open(written, 'rb') as file, open(os.path.join(folder, 'apart', f'm_x{column}_y{1 - row}.png'), 'rb') as was:
            assert file.read() == was.read()
    assert take('shared', quarters(colours, 512, True), 'color')['edges'] == 'shared'
    assert 'edges: shared' in said[0]

    # The ground's own normals, green up its image and down it; its detail alone; and mirrored.
    heights = terrain.metres(whole_heights(ground, terrain)).astype(numpy.float64)
    down, across = numpy.gradient(heights)

    def normals(red, green):
        ways = numpy.stack([red, green, numpy.ones_like(red)], -1)
        ways /= numpy.linalg.norm(ways, axis=-1, keepdims=True)
        return quarters(numpy.round(ways * 32767 + 32768).astype(numpy.uint16), 257, True)

    assert take('down', normals(-across, -down), 'normal')['green'] == 'down' and len(said) == 1
    assert take('up', normals(-across, down), 'normal')['green'] == 'up' and len(said) == 1
    take('detail', normals(across * 0, down * 0), 'normal')
    assert "does not follow the ground's slopes" in said[0]
    take('mirrored', normals(across, down), 'normal')
    assert 'mirrored' in said[0]
    # Each upside down by itself, and put right.
    turned = {place: tile[::-1] for place, tile in normals(-across, down).items()}
    assert take('turned', turned, 'normal')['green'] == 'up' and 'upside down' in said[0]
    again = ground.read_image(os.path.join(terrain.folder, 'over', 'clusters', 'r0-c-1-normal.png'))[0]
    assert (again == normals(-across, down)[1, 0]).all()

    # One picture of the whole ground.
    ground.write_all({os.path.join(folder, 'all.png'): colours})
    assert bpy.ops.ground.import_tiles(
        filepath=os.path.join(folder, 'all.png'), terrain=terrain.path, what='color') == {'FINISHED'}
    assert os.path.exists(os.path.join(terrain.folder, 'over', 'whole-color.png'))
    refused(lambda: bpy.ops.ground.import_tiles(
        filepath=os.path.join(folder, 'all.png'), terrain=terrain.path, what='heights'), 'it is in colour')
    # Work that is not saved is not lost.
    ground.ground_object().data.vertices[3000].co.z += 1.0
    refused(lambda: bpy.ops.ground.import_tiles(
        filepath=os.path.join(folder, 'all.png'), terrain=terrain.path, what='color'), 'not saved')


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
    # Seven materials and the road's lines, of a colour and a surface each, and one that has another's.
    assert len(textures) == 16 and all(len(image.pixels) > 0 for image in textures)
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
    for folder in ('terrain', 'materials', 'textures', 'defs', 'models/landforms'):
        shutil.copytree(os.path.join(ASSETS, folder), root / folder)
    # One road alone, so that what a node of it does is not shared with another there.
    (root / BRIDGE).unlink()
    (root / TUNNEL).unlink()
    # And no maps over it but those a case lays there.
    shutil.rmtree(root / 'terrain/hills/over')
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
    files = {str(path.relative_to(terrain)): path.read_bytes() for path in terrain.rglob('*') if path.is_file()}
    roads = content / 'defs/roads/hills'
    return files | {f'road {path.name}': path.read_bytes() for path in roads.iterdir()}


def pixels(content, name):
    return np.asarray(Image.open(content / 'terrain/hills' / name))


def test_ground_opened_and_saved_unchanged_is_the_same_to_the_byte(content):
    before = files_of(content)
    times = {path: path.stat().st_mtime_ns for path in (content / 'terrain').rglob('*')}
    run('untouched', content)
    assert files_of(content) == before and len(before) == 25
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


def test_a_road_is_the_cooks_to_a_millimetre(content):
    run('road_formula', content)


def test_a_road_is_shown_as_its_nodes_are_moved_and_the_ground_stays_its_own(content):
    before = files_of(content)
    run('road', content)
    assert {name for name, saved in files_of(content).items() if saved != before[name]} == {'road ring.yaml'}


def test_a_road_has_a_bridge_and_posts_and_is_closed(content):
    shutil.copyfile(os.path.join(ASSETS, BRIDGE), content / BRIDGE)
    before = files_of(content)
    run('bridge', content)
    assert {name for name, saved in files_of(content).items() if saved != before[name]} == {'road bridge.yaml'}


def test_a_road_goes_through_a_hill_by_a_tunnel(content):
    shutil.copyfile(os.path.join(ASSETS, TUNNEL), content / TUNNEL)
    before = files_of(content)
    run('tunnel', content)
    assert {name for name, saved in files_of(content).items() if saved != before[name]} == {'road tunnel.yaml'}


def test_holes_are_painted_and_seen_through(content):
    before = files_of(content)
    run('holes', content)
    assert set(before) - set(files_of(content)) == {'hills/holes/r0-c-1.png'}


def test_a_road_is_made_and_taken_away(content):
    before = files_of(content)
    run('road_made', content)
    after = files_of(content)
    assert {name for name in {*before, *after} if before.get(name) != after.get(name)} == {
        'road ring.yaml', 'road spur.yaml', 'hills.terrain.yaml'}


def test_exported_heights_come_in_as_they_went_out_however_they_are_named_and_turned(content):
    before = files_of(content)
    run('import_heights', content)
    after = files_of(content)
    kept = {name for name in before if not re.fullmatch(r'hills/r-?\d+-c-?\d+\.png', name)}
    assert {name: after[name] for name in kept} == {name: before[name] for name in kept}


def test_an_exported_mask_is_a_materials_paint(content):
    before = files_of(content)
    run('import_paint', content)
    after = files_of(content)
    assert {name for name in before.keys() | after.keys() if before.get(name) != after.get(name)} <= {
        f'hills/gravel/{name}.png' for name in CLUSTERS}


def test_exported_maps_are_laid_where_the_cook_reads_them_and_say_how_they_lie(content):
    run('import_maps', content)
    text = (content / 'terrain/hills.terrain.yaml').read_text()
    assert yaml.safe_load(text)['over'] == {'edges': 'shared', 'green': 'up'}


def test_the_maps_over_the_ground_are_shown_and_the_colour_is_painted(content):
    run('over', content)


def test_the_panel_offers_what_there_is(content):
    run('panel', content)


def test_a_material_is_added_and_paint_taken_away(content):
    before = (content / 'terrain/hills.terrain.yaml').read_text()
    run('material', content)
    after = (content / 'terrain/hills.terrain.yaml').read_text()
    assert after == before.replace('[24, 31]', '[20, 31]').replace(
        '# What grows on them', '  - material: concrete\n# What grows on them')
    assert pixels(content, 'concrete/r0-c-1.png')[100, 50] == 255
    # A cluster with none has no file.
    assert not (content / 'terrain/hills/dirt/r0-c-1.png').exists()
    assert [path.name for path in (content / 'terrain/hills/concrete').iterdir()] == ['r0-c-1.png']


def test_plants_are_painted_and_a_kind_the_terrain_lacks_is_added(content):
    with open(content / 'defs' / 'plants' / 'moss.yaml', 'w') as file:
        file.write('version: 1\nmodels: [models/plants/grass-tuft.glb]\ndensity: 4\n')
    was = files_of(content)
    run('plants', content)
    now = files_of(content)
    terrain, moss = 'hills.terrain.yaml', 'hills/plants/moss/r0-c-1.png'
    assert {path for path in was.keys() | now.keys() if was.get(path) != now.get(path)} == {terrain, moss}
    changed = [each for each in zip(was[terrain].splitlines(), now[terrain].splitlines()) if each[0] != each[1]]
    assert changed == [(plants := changed[0][0], plants[:-1] + b', moss]')] and plants.startswith(b'plants: [grass')
    paint = pixels(content, 'plants/moss/r0-c-1.png')
    assert paint[9, 7] == 200 and paint.sum() == 200


def test_a_blend_file_keeps_the_paint(content):
    before = files_of(content)
    run('blend_file', content)
    assert files_of(content) == before


def test_a_save_is_copied_for_the_running_game(content):
    live = content.with_name('content-live')
    shutil.copytree(content, live)
    # Behind the source, as a build's copy is once a file has been edited.
    (live / 'terrain/hills/r0-c0.png').write_bytes(b'old')
    (live / 'defs/roads/hills/ring.yaml').write_bytes(b'old')
    run('live', content)
    assert pixels(live, 'gravel/r0-c-1.png')[3, 500] == 77
    assert (live / 'defs/roads/hills/ring.yaml').read_bytes() == files_of(content)['road ring.yaml']
    copied = files_of(live)
    copied['hills/gravel/r0-c-1.png'] = files_of(content)['hills/gravel/r0-c-1.png']
    assert copied == files_of(content) and 'hills/dirt/r0-c-1.png' not in copied


def test_the_ground_is_shown_in_the_game_and_the_game_closed(content):
    # A checkout with a build in it, whose programs only say that they ran.
    checkout = content.with_name('checkout')
    assets = checkout / 'source/samples/ground/assets'
    build = checkout / 'build/clang-debug/source'
    staged = build / 'samples/ground/assets-source'
    shutil.copytree(content, assets)
    shutil.copytree(content, staged)
    (staged / 'defs/roads/hills/gone.yaml').write_bytes((assets / 'defs/roads/hills/ring.yaml').read_bytes())
    said = assets.parent / 'said'
    for path, script in (
            (build / 'samples/ground/ground', f'echo game >> {said}; exec sleep 60'),
            (build / 'tools/cook/jettison_cook',
             f'echo "cook $3" | sed "s/ $//" >> {said}; [ -e {assets.parent}/broken ] && echo "[error] no good" && exit 1; '
             '[ -z "$3" ] || exec sleep 60')):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(f'#!/bin/sh\n{script}\n')
        path.chmod(0o755)
    run('shown', assets)
    assert pixels(staged, 'gravel/r0-c-1.png')[3, 500] == 77
    assert files_of(staged) == files_of(assets)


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
