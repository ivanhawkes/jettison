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
    clothes.add_capsule(rig, 'Bone', Vector((0, 0, 0)), Vector((0, 0, 1)), 0.06)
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


def person(bpy, clothes):
    # A body on two bones, a trunk and a leg, round and 1.6 m tall, with weights to them.
    armature = bpy.data.armatures.new('Rig')
    rig = bpy.data.objects.new('Rig', armature)
    bpy.context.scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='EDIT')
    trunk = armature.edit_bones.new('trunk')
    trunk.head, trunk.tail = (0, 0, 0.8), (0, 0, 1.6)
    leg = armature.edit_bones.new('leg')
    leg.head, leg.tail, leg.parent = (0, 0, 0.8), (0, 0, 0), trunk
    bpy.ops.object.mode_set(mode='OBJECT')
    mesh = bpy.data.meshes.new('Body')
    tube(mesh, 0.15, 0.0, 1.6, 24, 33)
    body = bpy.data.objects.new('Body', mesh)
    bpy.context.scene.collection.objects.link(body)
    for name, mine in (('trunk', lambda z: z > 0.8), ('leg', lambda z: z <= 0.8)):
        body.vertex_groups.new(name=name).add([each.index for each in mesh.vertices if mine(each.co.z)], 1.0, 'REPLACE')
    body.parent = rig
    body.modifiers.new('Rig', 'ARMATURE').object = rig
    bpy.context.view_layer.update()
    return body


def tube(mesh, radius, low, high, sides, rows, gap=0.0, flare=0.0):
    # An upright tube, its sides meeting only where they are at one place, as a pattern's pieces do; with a gap, not there.
    import math
    points, faces, flat = [], [], []
    for row in range(rows):
        share = row / (rows - 1)
        height = high + (low - high) * share
        wide = radius + flare * share
        for side in range(sides + 1):
            turn = math.tau * side / sides * (1 - gap)
            points.append((wide * math.sin(turn), wide * math.cos(turn), height))
            flat.append((math.tau * wide * side / sides, height))
    across = sides + 1
    for row in range(rows - 1):
        for side in range(sides):
            one = row * across + side
            faces.append((one, one + 1, one + across + 1, one + across))
    mesh.from_pydata(points, [], faces)
    layer = mesh.uv_layers.new(name='pattern')
    for loop in mesh.loops:
        layer.uv[loop.index].vector = flat[loop.vertex_index]


def skirt(bpy, sides=80, rows=51, **shape):
    # A finished skirt, open down one side but for its seam, finer than is simulated.
    mesh = bpy.data.meshes.new('Skirt')
    tube(mesh, 0.17, 0.3, 1.3, sides, rows, flare=0.1, **shape)
    mesh.materials.append(bpy.data.materials.new('linen'))
    thing = bpy.data.objects.new('Skirt', mesh)
    bpy.context.scene.collection.objects.link(thing)
    bpy.context.view_layer.objects.active = thing
    thing.select_set(True)
    bpy.context.view_layer.update()
    return thing


def write_file(bpy, thing, path):
    for each in bpy.data.objects:
        each.select_set(each == thing)
    if path.endswith('.usdc'):
        bpy.ops.wm.usd_export(filepath=path, selected_objects_only=True)
    elif path.endswith('.fbx'):
        bpy.ops.export_scene.fbx(filepath=path, use_selection=True)
    elif path.endswith('.obj'):
        bpy.ops.wm.obj_export(filepath=path, export_selected_objects=True)
    else:
        bpy.ops.wm.alembic_export(filepath=path, selected=True, as_background_job=False)


def blender_files(path):
    # The wearer, and a skirt in each format.
    bpy, clothes = start()
    body = person(bpy, clothes)
    export(bpy, path)
    thing = skirt(bpy)
    folder = os.path.dirname(path)
    for ending in ('usdc', 'fbx', 'obj', 'abc'):
        write_file(bpy, thing, os.path.join(folder, f'skirt-{ending}.{ending}'))
    thing.scale = (100, 100, 100)
    write_file(bpy, thing, os.path.join(folder, 'huge.obj'))
    bare = bpy.data.objects.new('Bare', bpy.data.meshes.new('Bare'))
    bare.data.from_pydata([(0, 0, 0), (1, 0, 0)], [(0, 1)], [])
    bpy.context.scene.collection.objects.link(bare)
    write_file(bpy, bare, os.path.join(folder, 'bare.obj'))


def state(bpy):
    # All that Make a Garment may have done.
    found = {}
    for thing in sorted(bpy.data.objects, key=lambda each: each.name):
        found[thing.name] = [list(map(tuple, thing.matrix_world))]
        if thing.type == 'MESH':
            found[thing.name] += [
                [tuple(each.co) for each in thing.data.vertices],
                [sorted((thing.vertex_groups[each.group].name, each.weight) for each in vertex.groups)
                 for vertex in thing.data.vertices],
                [each.name for each in thing.modifiers],
                (thing.jettison_garment.worn, thing.jettison_garment.cloth, thing.jettison_garment.simulated)]
    return found


def blender_make(path):
    # Of a mesh with nothing but its shape: once, again over what an artist has painted, and each part undone.
    import numpy as np
    bpy, clothes = start()
    body = person(bpy, clothes)
    thing = skirt(bpy)
    assert bpy.ops.clothes.make() == {'FINISHED'}
    held = thing.jettison_garment.simulated
    assert held is not None and not thing.jettison_garment.worn and held.jettison_garment.worn
    assert len(thing.data.vertices) == 80 * 51, 'its seam is sewn'
    assert len(held.data.vertices) < len(thing.data.vertices) / 2
    assert not clothes.check(), [each[1] for each in clothes.check()]
    free = clothes.places_of(held)[:, 2], np.array(clothes.loose_of(held))
    assert (free[1][free[0] > 1.0] == 0).all() and (free[1][free[0] < 0.4] > 0.9).all()
    assert clothes.rods_of(clothes.rig_of(body))
    assert any(group.name == 'Covered Skirt' for group in body.vertex_groups)

    # An artist's paint on each of what can be painted.
    held.vertex_groups[clothes.LOOSE].add([0, 1, 2], 0.123, 'REPLACE')
    thing.vertex_groups['trunk'].add([5], 0.4, 'REPLACE')
    body.vertex_groups['Covered Skirt'].add([7], 1.0, 'REPLACE')
    held.jettison_garment.cloth, held.jettison_garment.reach = 'silk', 0.3
    before = state(bpy)
    assert bpy.ops.clothes.make() == {'FINISHED'}
    assert state(bpy) == before

    # The simulated mesh made again keeps the paint, and its cloth.
    assert bpy.ops.clothes.make_simulated(spacing=0.06) == {'FINISHED'}
    again = thing.jettison_garment.simulated
    assert again.name == 'Skirt-cloth' and again.jettison_garment.cloth == 'silk'
    height, loose = clothes.places_of(again)[:, 2], np.array(clothes.loose_of(again))
    assert (loose[height < 0.35] > 0.9).all() and (loose[height > 1.0] < 0.2).all()

    # Each part again alone leaves the others be.
    for part in ('close_seams', 'take_weights', 'start_loose', 'add_rods', 'cover'):
        bpy.context.view_layer.objects.active = again
        assert getattr(bpy.ops.clothes, part)() == {'FINISHED'}, part
    assert bpy.ops.clothes.add_rod(bone='leg') == {'FINISHED'}
    assert not [each for each in clothes.check() if each[0]]
    export(bpy, path, export_extras=True)


def blender_hand(path):
    # A hand that hangs inside the skirt at rest gives it no weights, and it and its arm go over the skirt.
    bpy, clothes = start()
    body = person(bpy, clothes)
    rig = clothes.rig_of(body)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='EDIT')
    bones = rig.data.edit_bones
    arm = bones.new('arm')
    arm.head, arm.tail, arm.parent = (0.15, 0, 1.5), (0.21, 0, 0.8), bones['trunk']
    hand = bones.new('hand')
    hand.head, hand.tail, hand.parent = (0.21, 0, 0.8), (0.21, 0, 0.6), arm
    bpy.ops.object.mode_set(mode='OBJECT')
    for bone, across, height in (('hand', 0.21, 0.7), ('arm', 0.35, 1.45)):
        bpy.ops.mesh.primitive_cube_add(size=0.04, location=(across, 0, height))
        part = bpy.context.object
        part.scale.z = 4
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        part.vertex_groups.new(name=bone).add(range(8), 1.0, 'REPLACE')
        with bpy.context.temp_override(active_object=body, object=body, selected_editable_objects=[body, part]):
            bpy.ops.object.join()
    thing = skirt(bpy)
    assert bpy.ops.clothes.make() == {'FINISHED'}
    for each in (thing, thing.jettison_garment.simulated):
        given = clothes.weights_of(each, ['hand', 'leg', 'trunk'])
        assert given[:, 0].max() == 0 and given.sum(1).min() > 0.99

    # Each as what it is of is: the hand a box 4 cm across, the leg round and 30.
    rods = {rod.bone: rod for rod in clothes.rods_of(rig)}
    assert {bone: rod.over for bone, rod in rods.items()} == {'leg': False, 'trunk': False, 'hand': True}
    for bone, across, most_round in (('hand', 0.02, 0.3), ('leg', 0.15, 1.0)):
        sizes = rods[bone].sections + rods[bone].radii[:, None]
        assert (abs(sizes - across) < 0.1 * across).all(), (bone, sizes)
        assert rods[bone].radii.max() <= most_round * sizes.max() * 1.01, (bone, rods[bone].radii)
    assert rods['leg'].radii.min() > 0.9 * 0.15
    assert not clothes.check(), [each[1] for each in clothes.check()]
    export(bpy, path)


def blender_hip(path):
    # A limb's rod that stops short of its square end goes on over it, and one that has all of it is left as it is.
    bpy, clothes = start()
    import numpy as np
    bpy.ops.object.armature_add()
    rig = bpy.context.object
    turns = np.linspace(0, 2 * np.pi, 24, endpoint=False)
    limb = np.array([(0.055 * np.cos(turn), 0.055 * np.sin(turn), height)
                     for turn in turns for height in np.linspace(0.05, 0.9, 80)])
    rod = clothes.add_capsule(rig, 'Bone', (0, 0, 0.12), (0, 0, 0.88), 0.06)
    before = clothes.past_rods(rig, limb)
    clothes.lengthen(rig, rod, limb)
    after = clothes.past_rods(rig, limb)
    assert before > 0.01 and after <= clothes.SLIGHT, (before, after)
    only, = clothes.rods_of(rig)
    assert abs(only.end[2] - 0.88) < 1e-4 and only.start[2] < 0.1 and abs(only.radii - 0.06).max() < 1e-4
    was = rod.matrix_basis.copy()
    clothes.lengthen(rig, rod, limb)
    assert rod.matrix_basis == was


def blender_nothing(path):
    # The guide's coat from nothing: some of the body's own faces, copied, grown off it and drawn down.
    bpy, clothes = start()
    body = person(bpy, clothes)
    bpy.context.view_layer.objects.active = body
    body.select_set(True)
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='DESELECT')
    bpy.ops.object.mode_set(mode='OBJECT')
    for face in body.data.polygons:
        face.select = 0.9 < face.center.z < 1.4
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_mode(type='FACE')
    bpy.ops.mesh.duplicate()
    bpy.ops.mesh.separate(type='SELECTED')
    bpy.ops.object.mode_set(mode='OBJECT')
    coat, = (each for each in bpy.data.objects if each.type == 'MESH' and each != body)
    coat.name = coat.data.name = 'Coat'
    bpy.ops.object.select_all(action='DESELECT')
    bpy.context.view_layer.objects.active = coat
    coat.select_set(True)
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.mesh.remove_doubles(threshold=0.0001)
    bpy.ops.transform.shrink_fatten(value=0.03)
    for _ in range(12):
        bpy.ops.object.mode_set(mode='OBJECT')
        low = min(each.co.z for each in coat.data.vertices)
        for each in coat.data.vertices:
            each.select = each.co.z < low + 0.001
        for each in coat.data.edges:
            each.select = all(coat.data.vertices[end].select for end in each.vertices)
        for each in coat.data.polygons:
            each.select = False
        bpy.ops.object.mode_set(mode='EDIT')
        bpy.ops.mesh.select_mode(type='EDGE')
        bpy.ops.mesh.extrude_region_move(TRANSFORM_OT_translate={'value': (0, 0, -0.045)})
    bpy.ops.object.mode_set(mode='OBJECT')
    assert bpy.ops.clothes.make() == {'FINISHED'}
    assert coat.jettison_garment.worn, 'coarse enough to be simulated itself'
    assert not clothes.check(), [each[1] for each in clothes.check()]
    export(bpy, path)


def blender_undo(path):
    bpy, clothes = start()
    person(bpy, clothes)
    skirt(bpy)
    bpy.ops.ed.undo_push(message='before')
    before = state(bpy)
    names = set(bpy.data.objects.keys())
    assert bpy.ops.clothes.make('EXEC_DEFAULT', True) == {'FINISHED'}
    assert set(bpy.data.objects.keys()) != names
    bpy.ops.ed.undo()
    assert state(bpy) == before
    export(bpy, path)


def blender_wrong(path):
    # Each thing that can be wrong, and what is said of it.
    bpy, clothes = start()

    def fresh(**shape):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        import addon_utils
        addon_utils.enable('jettison_clothes', default_set=True)
        clothes = sys.modules['jettison_clothes']
        body = person(bpy, clothes)
        thing = skirt(bpy, 24, 26, **shape)
        clothes.wear(thing, body)
        thing.jettison_garment.worn = True
        return clothes, body, thing

    def says(refused, *words):
        found = sys.modules['jettison_clothes'].check()
        hit = [each for each in found if all(word in each[1] for word in words)]
        assert hit and hit[0][0] == refused, (words, [each[:2] for each in found])
        return hit[0]

    clothes, body, thing = fresh()
    says(True, "'Skirt' has 650 vertices with no weights to a bone, one at (", 'Take Weights from the Body')
    clothes.close_seams(thing)
    clothes.take_weights(thing, body)
    says(True, 'is held everywhere', 'Paint How Free')
    clothes.start_loose(thing)
    says(False, 'has no body to lie on', 'Add the Rods')
    clothes.add_rods(thing, body)
    assert not clothes.check()

    # The exporter stops at what the game would refuse, with the reason, and leaves nothing of its own behind.
    clothes.set_weights(thing, clothes.LOOSE, [1.0] * len(thing.data.vertices))
    _, text, place, name = says(True, 'is free and that nothing holds', 'Close the Seams, or paint some of it 0')
    assert name == 'Skirt' and place is not None
    try:
        bpy.ops.export_scene.gltf(filepath=path, export_format='GLB')
        stopped = False
    except RuntimeError as error:
        stopped = 'critical' in str(error).lower()
    assert stopped and not os.path.exists(path)
    assert not [each.name for each in thing.data.attributes if each.name.startswith('_')]

    clothes.start_loose(thing)
    thing.scale = (100, 100, 100)
    bpy.context.view_layer.update()
    says(True, 'is 100 m at its longest', 'Object, Apply, Scale')
    thing.scale = (0.01, 0.01, 0.01)
    bpy.context.view_layer.update()
    says(True, 'is 0.01 m at its longest')

    clothes, body, thing = fresh(gap=0.0005)
    clothes.take_weights(thing, body)
    clothes.start_loose(thing)
    clothes.add_rods(thing, body)
    says(False, 'has a seam left open at (', 'Close the Seams')
    clothes.close_seams(thing, 0.002)
    assert not clothes.check()

    # Too many to simulate.
    clothes.start_loose(thing)
    most, clothes.MOST_FREE = clothes.MOST_FREE, 100
    says(True, 'too many to simulate, at most 100', 'Make the Simulated Mesh')
    clothes.MOST_FREE = most

    # A pattern that is none.
    thing.jettison_garment.pattern = 'nothing'
    says(True, "has no UV map 'nothing'")
    thing.jettison_garment.pattern = 'pattern'
    assert not clothes.check()
    layer = thing.data.uv_layers['pattern']
    for loop in thing.data.loops:
        if thing.data.vertices[loop.vertex_index].co.z < 0.5:
            layer.uv[loop.index].vector.x *= 5
    says(True, 'times as long on its pattern')
    thing.jettison_garment.pattern = ''

    # Started inside the body, a little and deep.
    for rod in [each for each in bpy.data.objects if each.name.startswith(clothes.CAPSULE)]:
        bpy.data.objects.remove(rod)
    clothes.add_capsule(clothes.rig_of(thing), 'leg', (0, 0, 0.8), (0, 0, 0.1), 0.26)
    says(False, "cm inside the rod on 'leg' at (", 'will be pushed')
    clothes.add_capsule(clothes.rig_of(thing), 'leg', (0, 0, 0.8), (0, 0, 0.1), 0.5)
    says(True, "cm inside the rod on 'leg' at (", 'would burst')

    # A body that stands out past thin rods.
    for rod in [each for each in bpy.data.objects if each.name.startswith(clothes.CAPSULE)]:
        bpy.data.objects.remove(rod)
    clothes.add_capsule(clothes.rig_of(thing), 'leg', (0, 0, 0.8), (0, 0, 0.1), 0.05)
    says(False, 'over a body that stands 11 cm out past its rods', "widen the rod on 'leg'")

    # A finished mesh that has left what is simulated for it.
    made = clothes.make_simulated(thing)
    thing.data.vertices[0].co.x += 1
    says(True, "'Skirt' is 0.", "from 'Skirt-cloth', which it follows")
    assert made.jettison_garment.worn

    # Nobody there to wear it.
    bpy.data.objects.remove(body)
    thing.jettison_garment.body = None
    for each in (thing, made):
        each.modifiers.clear()
    try:
        clothes.make(thing)
        told = ''
    except clothes.ClothesError as error:
        told = str(error)
    assert 'nobody to wear it' in told
    open(path, 'wb').write(b'')


def blender_standin(path):
    # A stand-in for Marvelous Designer's USD, which nobody here has seen: made by USD's own library as it is said to
    # write one, in centimetres, in pieces that meet and are not joined, the coarse mesh it simulated beside the finished
    # one, and the flat pattern as a second set of texture coordinates.
    from pxr import Gf, Sdf, Usd, UsdGeom, Vt
    bpy, clothes = start()
    person(bpy, clothes)
    export(bpy, path)
    stage = Usd.Stage.CreateNew(os.path.join(os.path.dirname(path), 'standin.usda'))
    UsdGeom.SetStageUpAxis(stage, UsdGeom.Tokens.y)
    UsdGeom.SetStageMetersPerUnit(stage, 0.01)
    top = UsdGeom.Xform.Define(stage, '/Garment')
    stage.SetDefaultPrim(top.GetPrim())
    for name, sides, rows in (('Render', 80, 51), ('Simulated', 24, 26)):
        mesh = bpy.data.meshes.new(name)
        tube(mesh, 0.17, 0.3, 1.3, sides, rows, flare=0.1)
        # Two pieces, front and back, whose edges meet.
        for piece, mine in (('Front', lambda face: face % sides < sides // 2), ('Back', lambda face: face % sides >= sides // 2)):
            made = UsdGeom.Mesh.Define(stage, f'/Garment/{name}_{piece}')
            made.CreatePointsAttr(Vt.Vec3fArray([Gf.Vec3f(100 * v.co.x, 100 * v.co.z, -100 * v.co.y) for v in mesh.vertices]))
            faces = [face for face in mesh.polygons if mine(face.index)]
            made.CreateFaceVertexCountsAttr([4] * len(faces))
            made.CreateFaceVertexIndicesAttr([vertex for face in faces for vertex in face.vertices])
            made.CreateSubdivisionSchemeAttr(UsdGeom.Tokens.none)
            flat = UsdGeom.PrimvarsAPI(made).CreatePrimvar(
                'pattern', Sdf.ValueTypeNames.TexCoord2fArray, UsdGeom.Tokens.faceVarying)
            layer = mesh.uv_layers['pattern']
            flat.Set(Vt.Vec2fArray([Gf.Vec2f(*(100 * layer.uv[loop].vector)) for face in faces for loop in face.loop_indices]))
    stage.Save()


def in_blender(folder, *arguments):
    # In folders of its own, so that the user's Blender is neither read nor changed.
    own = {'BLENDER_USER_RESOURCES': str(folder / 'blender'), 'XDG_CACHE_HOME': str(folder / 'cache')}
    return subprocess.run(
        ['blender', '--background', '--factory-startup', '--python-exit-code', '1', '--python', *map(str, arguments)],
        check=False, env={**os.environ, **own}, capture_output=True, text=True, timeout=300)


def read(path):
    data = path.read_bytes()
    length, = struct.unpack_from('<I', data, 12)
    return json.loads(data[20:20 + length]), data[28 + length:]


def run(case, folder):
    path = folder / f'{case}.glb'
    done = in_blender(folder, os.path.abspath(__file__), '--', case, path)
    assert done.returncode == 0, done.stdout[-3000:] + done.stderr[-3000:]
    return read(path) if path.exists() and path.stat().st_size else (None, None)


def bring(folder, wearer, *arguments):
    return in_blender(folder, os.path.join(HERE, 'bring_clothes.py'), '--', wearer, *arguments, '--out', folder / 'out')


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

    # A rod a metre long and 6 cm round, its ends as round: half of it is 56 cm, and its middle the bone's.
    rod, = (node for node in file['nodes'] if node['name'] == 'capsule-Bone')
    assert [round(size, 5) for size in rod['scale']] == [0.06, 0.56, 0.06]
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


def meshes_of(file):
    return {mesh['name']: mesh for mesh in file['meshes']}


def triangles(file, mesh):
    return sum(file['accessors'][each['indices']]['count'] // 3 for each in mesh['primitives'])


def test_a_garment_is_made_of_any_mesh_and_made_again_loses_nothing(tmp_path):
    file, _ = run('make', tmp_path)
    meshes = meshes_of(file)
    assert meshes['Skirt']['extras']['garment'] == {'follows': 'Skirt-cloth'}
    assert meshes['Skirt-cloth']['extras']['garment'] == {'cloth': 'silk', 'reach': 0.3}
    assert '_FREE' in meshes['Skirt-cloth']['primitives'][0]['attributes']
    assert '_FREE' not in meshes['Skirt']['primitives'][0]['attributes']

    # The body's skin under what is held is not in the file, nor how it was told.
    assert 0 < triangles(file, meshes['Body']) < 2 * 24 * 32
    assert not any('_COVERED' in each['attributes'] for mesh in file['meshes'] for each in mesh['primitives'])


def test_a_hand_beside_the_cloth_is_no_part_of_what_it_is_worn_on(tmp_path):
    run('hand', tmp_path)


def test_a_limbs_rod_goes_on_over_its_square_end(tmp_path):
    run('hip', tmp_path)


def test_the_guides_coat_from_nothing_is_a_garment(tmp_path):
    file, _ = run('nothing', tmp_path)
    assert meshes_of(file)['Coat']['extras']['garment'] == {'cloth': 'wool', 'reach': 0.6}


def test_making_a_garment_is_undone_in_one_step(tmp_path):
    run('undo', tmp_path)


def test_each_thing_that_is_wrong_is_said_with_where_and_what_to_do(tmp_path):
    run('wrong', tmp_path)


def test_every_kind_of_file_is_brought_in_with_no_window_many_at_once(tmp_path):
    run('files', tmp_path)
    kinds = ('usdc', 'fbx', 'obj', 'abc')
    done = bring(tmp_path, tmp_path / 'files.glb', *(tmp_path / f'skirt-{kind}.{kind}' for kind in kinds),
                 tmp_path / 'huge.obj', tmp_path / 'bare.obj', tmp_path / 'none.usd', tmp_path / 'skirt.txt', '--cloth', 'leather')
    assert done.returncode == 1, done.stdout[-3000:]
    assert 'huge.obj: scaled by 0.01' in done.stdout
    assert "bare.obj: REFUSED: " in done.stdout and 'has no mesh with faces in it' in done.stdout
    assert "none.usd: REFUSED: " in done.stdout and 'is not there' in done.stdout
    assert 'skirt.txt: REFUSED: ' in done.stdout and 'is of no kind that is read' in done.stdout
    sizes = set()
    for name in (*(f'skirt-{kind}' for kind in kinds), 'huge'):
        file, _ = read(tmp_path / 'out' / f'{name}.glb')
        meshes = meshes_of(file)
        assert meshes[name]['extras']['garment'] == {'follows': f'{name}-cloth'}
        assert meshes[f'{name}-cloth']['extras']['garment'] == {'cloth': 'leather', 'reach': 0.6}
        assert triangles(file, meshes[name]) == 2 * 80 * 50, name
        accessor = file['accessors'][meshes[name]['primitives'][0]['attributes']['POSITION']]
        sizes.add(tuple(round(high - low, 3) for high, low in zip(accessor['max'], accessor['min'])))
        assert len(file['skins']) == 1 and any(node['name'].startswith('capsule-') for node in file['nodes'])
    assert sizes == {(0.54, 1.0, 0.54)}

    # All well, it says so by its exit code.
    assert bring(tmp_path, tmp_path / 'files.glb', tmp_path / 'skirt-obj.obj').returncode == 0


def test_a_stand_in_for_marvelous_designers_usd_is_sewn_and_keeps_its_pattern(tmp_path):
    # Its own files are untested until there is a licence (docs/clothes.md).
    run('standin', tmp_path)
    done = bring(tmp_path, tmp_path / 'standin.glb', tmp_path / 'standin.usda')
    assert done.returncode == 0, done.stdout[-3000:]
    assert 'vertices sewn' in done.stdout
    file, _ = read(tmp_path / 'out' / 'standin.glb')
    meshes = meshes_of(file)
    assert meshes['standin']['extras']['garment'] == {'follows': 'standin-cloth'}
    held = meshes['standin-cloth']
    assert held['extras']['garment'] == {'cloth': 'wool', 'reach': 0.6}
    assert '_PATTERN' in held['primitives'][0]['attributes']
    assert triangles(file, held) == 2 * 24 * 25, 'the coarse mesh that came is the one simulated'
