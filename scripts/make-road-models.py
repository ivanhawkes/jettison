# Rebuilds what stands beside the ground sample's roads, in source/samples/ground/assets/models/road, with Blender,
# headless, no window:
#
#   blender -b --factory-startup --python scripts/make-road-models.py
#
# Each stands at the origin with its +X away from the road, as defs/roadside has them (docs/terrain.md, "Bridges, and
# what stands beside a road"), in metres, and reaches a little into the ground, which is not level across it. post.glb
# is a marker post; barrier.glb is 4 m of steel barrier on two posts, its beam towards the road, and kerb.glb 2 m of
# kerb, each to be set end to end. Their materials are the library's, by name. Nothing is random: the same script makes
# the same files.
import os
import bpy

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'source', 'samples', 'ground', 'assets', 'models',
                   'road')

# How far each goes into the ground.
DEPTH = 0.4

BARRIER = 4.0
KERB = 2.0


def box(name, material, least, most):
    # Blender's axes, its Y along the road.
    corners = [(x, y, z) for x in (least[0], most[0]) for y in (least[1], most[1]) for z in (least[2], most[2])]
    faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    return name, material, corners, faces


def sweep(name, material, outline, length):
    # An outline across the road, clockwise as the road goes, drawn out along it.
    count = len(outline)
    corners = [(x, y, z) for y in (-length / 2.0, length / 2.0) for x, z in outline]
    faces = [(index, (index + 1) % count, (index + 1) % count + count, index + count) for index in range(count)]
    return name, material, corners, [*faces, tuple(range(count))[::-1], tuple(range(count, 2 * count))]


def export(name, shapes):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    for part, material, corners, faces in shapes:
        mesh = bpy.data.meshes.new(part)
        mesh.from_pydata(corners, [], faces)
        # Metres each way, by the way a face looks most.
        uvs = mesh.uv_layers.new(name='UVMap').data
        for face in mesh.polygons:
            axis = max(range(3), key=lambda each: abs(face.normal[each]))
            for loop in face.loop_indices:
                place = mesh.vertices[mesh.loops[loop].vertex_index].co
                uvs[loop].uv = [value for each, value in enumerate(place) if each != axis]
        mesh.materials.append(bpy.data.materials.get(material) or bpy.data.materials.new(material))
        bpy.context.scene.collection.objects.link(bpy.data.objects.new(part, mesh))
    os.makedirs(OUT, exist_ok=True)
    bpy.ops.export_scene.gltf(
        filepath=os.path.join(OUT, f'{name}.glb'), export_format='GLB', export_yup=True, export_apply=True,
        export_animations=False)


export('post', [
    box('foot', 'road-white', (-0.05, -0.05, -DEPTH), (0.05, 0.05, 0.75)),
    box('band', 'road-red', (-0.052, -0.052, 0.75), (0.052, 0.052, 0.9)),
    box('top', 'road-white', (-0.05, -0.05, 0.9), (0.05, 0.05, 1.0))])
export('barrier', [
    *(box(f'post {at}', 'road-steel', (0.02, at - 0.05, -DEPTH), (0.12, at + 0.05, 0.7)) for at in (-1.0, 1.0)),
    # Folded in two waves, as such a beam is.
    sweep('beam', 'road-steel', [(0.02, 0.4), (-0.06, 0.47), (-0.06, 0.52), (0.0, 0.57), (-0.06, 0.62), (-0.06, 0.67),
                                 (0.02, 0.74)], BARRIER)])
export('kerb', [sweep('kerb', 'concrete', [(0.2, -DEPTH), (0.0, -DEPTH), (0.0, 0.08), (0.03, 0.12), (0.2, 0.12)],
                      KERB)])
