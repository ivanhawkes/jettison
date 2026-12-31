# A Blender add-on that makes garments of meshes, whichever tool cut them (docs/clothes.md): it brings them in from files,
# welds their seams, takes their weights from the wearer's body, makes the mesh that is simulated, has their looseness as a
# vertex group to paint, stands rods on the bones for them to lie on, hides the skin beneath, says what is wrong, and
# writes all of it into what the glTF exporter exports, for the cook (Geometry::Garment says what is in the file).
import itertools
import math
import os

import bmesh
import bpy
import numpy as np
from bpy_extras.io_utils import ImportHelper
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree
from mathutils.geometry import barycentric_transform
from mathutils.kdtree import KDTree

bl_info = {
    'name': 'Jettison clothes',
    'description': 'Makes garments of meshes, which the game simulates as cloth',
    'category': 'Physics',
    'blender': (5, 3, 0),
    'location': '3D View, the sidebar, Clothes',
}

# The vertex group that says how free a garment is, from 0, held to the skin, to 1, which may go its whole reach. It is a
# group, and not the attribute the file has, as Weight Paint paints groups.
LOOSE = 'Loose'
# And those of a body that say what of it is covered, each by the garment it names.
COVERED = 'Covered '

# As the file has them (Geometry::kFreeAttribute, kPatternAttribute, kCapsuleNodePrefix, and Extras.h's names), but the
# last, which the exporter's hook takes out again.
FREE, PATTERN, HIDDEN = '_FREE', '_PATTERN', '_COVERED'
CAPSULE = 'capsule-'
# What a rod is beyond a round limb, on its empty, as the file has it (Geometry::RodMark).
ROD = 'rod'

# The cloths the engine has; a game may have more (cloths/<name>.cloth.yaml).
CLOTHS = ('wool', 'silk', 'leather', 'canvas')

# As the engine and the cook hold a garment to (Garment.h's kMaxFreeVertices, Garment.cpp's kMostFullness, and the cook's
# Garments.cpp), so that what they would say is said here first.
MOST_FREE = 4096
FULLNESS = 2.0
SMALLEST, LARGEST = 0.05, 10.0
FURTHEST_FOLLOWED = 0.2
INSIDE, DEEP_INSIDE = 0.01, 0.07
PAST_RODS, BENEATH = 0.03, 0.15
# How much of the body a fitted rod holds, in hundredths: what little stands out further would have it too wide elsewhere.
WITHIN = 99
# How far apart the places on the body are that it is fitted to, how long the slices, how large a part has a rod of its own,
# the thinnest of one, how near two bones meet, and how far past its rods the body may stand unseen, all in metres; and how
# many places are enough.
DENSE, SLICE, SMALL, THIN, MEETS, SLIGHT = 0.005, 0.03, 0.06, 0.005, 0.01, 0.002
PLACES = 1500
# What is tried of it: how far it is turned, how much wider it is at its far end, and how round its corners are.
TURN, TAPERS, ROUNDS = math.radians(5), np.linspace(-0.6, 0.6, 25), (1.0, 0.8, 0.6, 0.4, 0.25, 0.1)
OPEN_SEAM = 0.002
# The share of what is free of a garment that follows a bone, from which it lies on that part of the body.
FOLLOWED = 0.01

# In metres: two edges to be sewn are no further apart than this, and what is held to the skin is covered no nearer the
# cloth than it stands off it by the other.
SEAM = 0.001
COVER = 0.05

# How far apart the vertices of a simulated mesh are, in metres, and what share of that a mesh's own may be and be
# simulated itself.
SPACING = 0.04
FINE = 0.6

# The bones a vertex may follow, as the exporter writes no more unasked.
INFLUENCES = 4
# How far off the body cloth hangs too free to have one bone's weights, in metres, and how often those are smoothed.
HANGING, SMOOTHINGS = 0.05, 12
# How much further off than the nearest skin the skin behind the cloth may be, in metres, and what is taken for a step.
BESIDE, APART = 0.1, 1e-5

FILES = {
    '.usd': 'usd', '.usda': 'usd', '.usdc': 'usd', '.usdz': 'usd', '.fbx': 'fbx', '.obj': 'obj', '.abc': 'abc'}

# How Marvelous Designer's USD is told, all of it a guess until there is a real file of it (docs/clothes.md): among several
# meshes the simulated one by its name, and the flat pattern by its UV map's.
MARVELOUS_SIMULATED = ('sim',)
MARVELOUS_PATTERN = ('pattern', 'flat')


class ClothesError(Exception):
    pass


def suggest_cloths(self, context, text):
    return [name for name in CLOTHS if text.lower() in name]


def is_body(self, thing):
    return thing.type == 'MESH' and rig_of(thing) is not None and not is_garment(thing)


def is_mesh(self, thing):
    return thing.type == 'MESH' and thing != self.id_data


class Garment(bpy.types.PropertyGroup):
    # On the object of a garment's mesh.
    worn: bpy.props.BoolProperty(name='Garment', description='The game simulates this mesh as cloth')
    cloth: bpy.props.StringProperty(
        name='Cloth', description='What it is made of: the name of a cloths/<name>.cloth.yaml of the game', default='wool',
        search=suggest_cloths, search_options={'SUGGESTION'})
    reach: bpy.props.FloatProperty(
        name='Reach', description='How far the loosest of it may go from where the skin has it',
        subtype='DISTANCE', min=0.001, soft_max=2.0, default=0.6)
    body: bpy.props.PointerProperty(
        name='Wearer', description='The body it is worn by, whose weights it takes', type=bpy.types.Object, poll=is_body)
    simulated: bpy.props.PointerProperty(
        name='Simulated', description='The coarse mesh that is simulated for this one, which follows it',
        type=bpy.types.Object, poll=is_mesh)
    pattern: bpy.props.StringProperty(
        name='Pattern', description='The UV map that is the cloth as it was cut, flat; none to keep the lengths it is drawn at')


class Problem(bpy.types.PropertyGroup):
    text: bpy.props.StringProperty()
    refused: bpy.props.BoolProperty()
    thing: bpy.props.StringProperty()
    placed: bpy.props.BoolProperty()
    place: bpy.props.FloatVectorProperty(size=3)


def is_garment(thing):
    return thing.type == 'MESH' and (thing.jettison_garment.worn or thing.jettison_garment.simulated is not None)


def garments():
    return [thing for thing in bpy.data.objects if thing.type == 'MESH' and thing.jettison_garment.worn]


def followers():
    return [thing for thing in bpy.data.objects if thing.type == 'MESH' and thing.jettison_garment.simulated is not None]


def simulated_of(thing):
    # The mesh of a garment that is simulated: the one made for it, or itself.
    return thing.jettison_garment.simulated or thing


def rig_of(thing):
    return next((each.object for each in thing.modifiers if each.type == 'ARMATURE' and each.object), None)


def body_of(thing):
    # The body a garment is worn by: the one it names, or the one skinned mesh with the most to it.
    garment = thing.jettison_garment
    if garment.body is not None:
        return garment.body
    bodies = [each for each in bpy.context.scene.objects if is_body(None, each) and each != thing]
    return max(bodies, key=lambda each: len(each.data.vertices), default=None)


def places_of(thing):
    # Its vertices in the world, as they are drawn at rest.
    places = np.empty(len(thing.data.vertices) * 3)
    thing.data.vertices.foreach_get('co', places)
    turn = np.array(thing.matrix_world)
    return places.reshape(-1, 3) @ turn[:3, :3].T + turn[:3, 3]


def edges_of(mesh):
    edges = np.empty(len(mesh.edges) * 2, int)
    mesh.edges.foreach_get('vertices', edges)
    return edges.reshape(-1, 2)


def tree_of(thing):
    mesh = thing.data
    mesh.calc_loop_triangles()
    corners = np.empty(len(mesh.loop_triangles) * 3, int)
    mesh.loop_triangles.foreach_get('vertices', corners)
    corners = corners.reshape(-1, 3)
    return BVHTree.FromPolygons(places_of(thing).tolist(), corners.tolist()), corners


def weights_of(thing, names):
    # A column of weights for each of the named groups.
    column = {thing.vertex_groups[name].index: at for at, name in enumerate(names) if name in thing.vertex_groups}
    weights = np.zeros((len(thing.data.vertices), len(names)))
    for vertex in thing.data.vertices:
        for each in vertex.groups:
            if each.group in column:
                weights[vertex.index, column[each.group]] = each.weight
    return weights


def set_weights(thing, name, weights, which=None):
    group = thing.vertex_groups.get(name) or thing.vertex_groups.new(name=name)
    for vertex in range(len(weights)) if which is None else which:
        if weights[vertex] > 0:
            group.add([int(vertex)], float(weights[vertex]), 'REPLACE')
        else:
            group.remove([int(vertex)])


def bones_of(rig):
    return [bone.name for bone in rig.data.bones if bone.use_deform]


def loose_of(thing):
    # How free each vertex of the object's mesh is, by its group.
    return weights_of(thing, [LOOSE])[:, 0].tolist()


def normals_of(thing):
    normals = np.empty(len(thing.data.vertices) * 3)
    thing.data.vertices.foreach_get('normal', normals)
    normals = normals.reshape(-1, 3) @ np.array(thing.matrix_world.to_3x3().inverted_safe())
    return normals / np.maximum(np.linalg.norm(normals, axis=1), 1e-9)[:, None]


def on_surface(tree, corners, places, values, ways=None):
    # What each place has of the values at a surface's vertices, where it is nearest, and how far off that is. With the way
    # each place faces, what is straight behind it, if that is hardly further off, and else the nearest that faces as it
    # does: a coat's side is worn on the chest, and not on the arm that hangs against it.
    found = np.zeros((len(places), values.shape[1]))
    away = np.zeros(len(places))
    unit = Vector((1, 0, 0)), Vector((0, 1, 0)), Vector((0, 0, 1))
    nearest = [tree[0].find_nearest(Vector(place)) for place in places]
    if ways is not None:
        faces = np.array([Vector(way).dot(each[1]) for way, each in zip(ways, nearest)])

        # A mesh that is inside out faces the other way, all of it.
        ways = ways if (faces > 0).mean() >= 0.5 else -ways
        for index, place in enumerate(places):
            way, start, most = Vector(ways[index]), Vector(place), nearest[index][3] + BESIDE
            gone = 0.0
            while True:
                on, normal, face, off = tree[0].ray_cast(start, -way, most - gone)
                if on is None:
                    if way.dot(nearest[index][1]) <= 0:
                        alike = [each for each in tree[0].find_nearest_range(Vector(place), most) if way.dot(each[1]) > 0]
                        nearest[index] = min(alike, key=lambda each: each[3], default=nearest[index])
                    break
                gone += off
                if way.dot(normal) > 0:
                    nearest[index] = on, normal, face, gone
                    break
                # Out of a part it is inside of, and on.
                gone += APART
                start = on - APART * way
                if gone >= most:
                    most = gone
    for index, (on, _, face, off) in enumerate(nearest):
        away[index] = off
        ends = corners[face]
        shares = barycentric_transform(on, *(Vector(tree[1][end]) for end in ends), *unit)
        if not math.isfinite(sum(shares)):
            shares = Vector((1, 1, 1)) / 3
        found[index] = np.clip(np.array(shares), 0, 1) @ values[ends]
    return found, away


# --- The parts of making a garment. Each may be run again alone. ---


def close_seams(thing, reach=SEAM):
    # Sews the edges of the cloth that meet and are not joined, and nothing else. Returns how many vertices went.
    mesh = bmesh.new()
    mesh.from_mesh(thing.data)
    before = len(mesh.verts)
    scale = max(thing.matrix_world.to_scale())
    bmesh.ops.remove_doubles(
        mesh, verts=[each for each in mesh.verts if each.is_boundary or each.is_wire], dist=reach / scale)
    gone = before - len(mesh.verts)
    if gone:
        mesh.to_mesh(thing.data)
        thing.data.update()
    mesh.free()
    return gone


def wear(thing, body):
    # Hangs the garment on the body's skeleton.
    rig = rig_of(body)
    if rig is None:
        raise ClothesError(f"'{body.name}' has no skeleton: give it an Armature modifier")
    modifier = next((each for each in thing.modifiers if each.type == 'ARMATURE'), None)
    if modifier is None:
        modifier = thing.modifiers.new('Rig', 'ARMATURE')
    modifier.object = rig
    if thing.parent != rig:
        stands = thing.matrix_world.copy()
        thing.parent = rig
        thing.matrix_parent_inverse = Matrix.Identity(4)
        thing.matrix_world = stands
        bpy.context.view_layer.update()
    thing.jettison_garment.body = body


def astray(taken, edges, rig, bones, used):
    # Which vertices took the weights of a part they are only near, as a skirt takes a hand's that hangs against it: a patch
    # that follows a bone is worn on it if patches of that bone's own neighbours, those used of the body's, lead from it to
    # the largest of its piece.
    count = len(taken)
    most = taken.argmax(1)

    def patches(joined):
        patch = np.arange(count)
        while True:
            least = np.minimum(patch[joined[:, 0]], patch[joined[:, 1]])
            after = patch.copy()
            np.minimum.at(after, joined[:, 0], least)
            np.minimum.at(after, joined[:, 1], least)
            after = after[after]
            if (after == patch).all():
                return patch
            patch = after

    above = [next((each.name for each in rig.data.bones[bone].parent_recursive if each.name in used), None) for bone in bones]
    near = np.array([[
        one == other or bones[one] == above[other] or bones[other] == above[one] or
        (above[one] is not None and above[one] == above[other])
        for other in range(len(bones))] for one in range(len(bones))])
    ends = most[edges]
    reached = patches(edges[near[ends[:, 0], ends[:, 1]]])
    piece = patches(edges)
    sizes = np.bincount(patches(edges[ends[:, 0] == ends[:, 1]]), minlength=count)
    patch = patches(edges[ends[:, 0] == ends[:, 1]])
    order = np.argsort(sizes[patch])
    largest = np.zeros(count, int)
    largest[piece[order]] = order
    return reached != reached[largest[piece]]


def take_weights(thing, body, every=True):
    # The body's weights to its bones, where each vertex is nearest to it; every vertex's, or those that have none. Where
    # the cloth hangs off the body they are smoothed along it, or a skirt would be torn between one leg and the other.
    bones = bones_of(rig_of(body))
    own = weights_of(thing, bones)
    wanted = np.ones(len(own), bool) if every else own.sum(1) <= 0
    if not wanted.any():
        return 0
    tree, corners = tree_of(body)
    given = weights_of(body, bones)
    if not given.any():
        raise ClothesError(f"'{body.name}' has no weights to its bones to give")
    taken, away = on_surface((tree, places_of(body)), corners, places_of(thing), given, normals_of(thing))
    hanging = np.clip(away / HANGING, 0, 1)[:, None]
    edges = edges_of(thing.data)
    lost = astray(taken, edges, rig_of(body), bones, {bones[each] for each in np.unique(given[given.any(1)].argmax(1))})
    taken[lost] = 0
    while lost.any():
        # From the cloth about them inwards.
        about = np.zeros_like(taken)
        for one, other in ((0, 1), (1, 0)):
            into = lost[edges[:, one]] & ~lost[edges[:, other]]
            np.add.at(about, edges[into, one], taken[edges[into, other]])
        found = about.sum(1) > 0
        if not found.any():
            break
        taken[found] = about[found] / about[found].sum(1)[:, None]
        lost &= ~found
    count = np.bincount(edges.ravel(), minlength=len(taken))[:, None]
    for _ in range(SMOOTHINGS):
        about = np.zeros_like(taken)
        np.add.at(about, edges[:, 0], taken[edges[:, 1]])
        np.add.at(about, edges[:, 1], taken[edges[:, 0]])
        taken += hanging * np.where(count > 0, about / np.maximum(count, 1) - taken, 0)
    if taken.shape[1] > INFLUENCES:
        least = np.sort(taken, 1)[:, -INFLUENCES][:, None]
        taken[taken < least] = 0
    taken /= np.maximum(taken.sum(1), 1e-9)[:, None]
    which = np.flatnonzero(wanted)
    for column, bone in enumerate(bones):
        if taken[which, column].any() or bone in thing.vertex_groups:
            set_weights(thing, bone, taken[:, column], which)
    return len(which)


def start_loose(thing, above=None, over=None):
    # How free it is, to be painted from there: held above a height, looser below it until it is wholly free, and held
    # wherever it hangs from a bone that begins above, as a sleeve does from the shoulder.
    places = places_of(thing)
    low, high = places[:, 2].min(), places[:, 2].max()
    above = high - 0.4 * (high - low) if not above else above
    over = 0.6 * (above - low) if not over else over
    free = np.clip((above - places[:, 2]) / max(over, 1e-6), 0, 1)
    free = free * free * (3 - 2 * free)
    rig = rig_of(thing)
    if rig is not None:
        bones = bones_of(rig)
        up = np.array([
            max((rig.matrix_world @ each.head_local).z for each in (rig.data.bones[name], *rig.data.bones[name].parent_recursive))
            for name in bones])
        free[up[weights_of(thing, bones).argmax(1)] > above + SEAM] = 0
    set_weights(thing, LOOSE, free)


def mean_edge(thing):
    places, edges = places_of(thing), edges_of(thing.data)
    return float(np.linalg.norm(places[edges[:, 0]] - places[edges[:, 1]], axis=1).mean()) if len(edges) else 0.0


def make_simulated(thing, spacing=SPACING):
    # The coarse mesh that is simulated for a finished one, which then follows it. What was painted on the one before is
    # carried over.
    garment = thing.jettison_garment
    before = garment.simulated
    mesh = thing.data.copy()
    made = thing.copy()
    made.data = mesh
    made.name = mesh.name = f'{thing.name}-cloth'
    for collection in thing.users_collection:
        collection.objects.link(made)
    for modifier in list(made.modifiers):
        if modifier.type != 'ARMATURE':
            made.modifiers.remove(modifier)
    if mesh.shape_keys:
        made.shape_key_clear()
    mesh.materials.clear()
    close_seams(made)
    mesh.calc_loop_triangles()
    scale = abs(made.matrix_world.determinant()) ** (2 / 3)
    area = sum(each.area for each in mesh.loop_triangles) * scale
    wanted = area / (spacing * spacing * math.sqrt(3) / 4)
    if wanted < len(mesh.loop_triangles):
        # Before the skeleton's, and with that off, so that it is the mesh at rest that is made coarse.
        decimate = made.modifiers.new('Coarse', 'DECIMATE')
        decimate.ratio, decimate.use_collapse_triangulate = wanted / len(mesh.loop_triangles), True
        shown = [(each, each.show_viewport) for each in made.modifiers if each.type == 'ARMATURE']
        for each, _ in shown:
            each.show_viewport = False
        graph = bpy.context.evaluated_depsgraph_get()
        coarse = bpy.data.meshes.new_from_object(
            made.evaluated_get(graph), preserve_all_data_layers=True, depsgraph=graph)
        made.modifiers.remove(decimate)
        for each, is_shown in shown:
            each.show_viewport = is_shown
        made.data = coarse
        bpy.data.meshes.remove(mesh)
        coarse.name = made.name
    made.display_type, made.hide_render = 'WIRE', True
    own = made.jettison_garment
    own.worn, own.simulated = True, None
    if before is not None:
        old = before.jettison_garment
        own.cloth, own.reach, own.pattern = old.cloth, old.reach, old.pattern
        if LOOSE in before.vertex_groups:
            tree, corners = tree_of(before)
            free, _ = on_surface(
                (tree, places_of(before)), corners, places_of(made), np.array(loose_of(before))[:, None])
            set_weights(made, LOOSE, free[:, 0])
        name = before.name
        gone = before.data
        bpy.data.objects.remove(before)
        if not gone.users:
            bpy.data.meshes.remove(gone)
        made.name = made.data.name = name
    garment.simulated, garment.worn = made, False
    return made


def follow(thing, given):
    # Has a finished mesh follow one that was made for it.
    garment, own = thing.jettison_garment, given.jettison_garment
    own.worn, own.cloth, own.reach = True, garment.cloth, garment.reach
    if own.body is None:
        own.body = garment.body
    given.display_type, given.hide_render = 'WIRE', True
    garment.simulated, garment.worn = given, False


def pattern_scale(thing, name):
    # What takes the UV map to metres, by the cloth's whole area on either; and each edge's length on it to its drawn one.
    mesh = thing.data
    mesh.calc_loop_triangles()
    flat = np.empty(len(mesh.loops) * 2)
    mesh.uv_layers[name].uv.foreach_get('vector', flat)
    flat = flat.reshape(-1, 2)
    loops = np.array([each.loops[:] for each in mesh.loop_triangles])
    corners = np.array([each.vertices[:] for each in mesh.loop_triangles])
    places = places_of(thing)
    one, two = flat[loops[:, 1]] - flat[loops[:, 0]], flat[loops[:, 2]] - flat[loops[:, 0]]
    drawn = np.linalg.norm(np.cross(
        places[corners[:, 1]] - places[corners[:, 0]], places[corners[:, 2]] - places[corners[:, 0]]), axis=1).sum()
    cut = np.abs(one[:, 0] * two[:, 1] - one[:, 1] * two[:, 0]).sum()
    if not cut > 0:
        raise ClothesError(f"the UV map '{name}' of '{thing.name}' has no area, so it is no pattern")
    scale = math.sqrt(drawn / cut)
    ratios = np.stack([
        scale * np.linalg.norm(flat[loops[:, a]] - flat[loops[:, b]], axis=1) /
        np.maximum(np.linalg.norm(places[corners[:, a]] - places[corners[:, b]], axis=1), 1e-9)
        for a, b in ((0, 1), (1, 2), (2, 0))], 1)
    worst = np.unravel_index(np.abs(np.log(np.maximum(ratios, 1e-9))).argmax(), ratios.shape)
    return scale, float(ratios[worst]), places[corners[worst[0], worst[1]]]


def add_capsule(rig, bone, start, end, radius, name=None, deep=None, across=None, rod=None):
    # A rod from start to end, in the armature's space, that the bone carries: an empty along its own Z, scaled to half its
    # width and depth across, as round where it is as deep as it is wide, and to half its whole length along. Its core goes
    # from start to end, and what else it is (Rod) is in rod.
    start, end = Vector(start), Vector(end)
    deep = deep or radius
    rod = rod or {}
    ends = [min(radius, deep) * rod.get('round', 1.0) * (1 + way * rod.get('taper', 0.0)) for way in (-1, 1)]
    along = (end - start).normalized() if (end - start).length > 0 else Vector((0, 0, 1))
    start, end = start - ends[0] * along, end + ends[1] * along
    empty = bpy.data.objects.new(CAPSULE + (name or bone), None)
    empty.empty_display_type = 'SPHERE' if rod.get('round', 1.0) > 0.5 else 'CUBE'
    empty.empty_display_size = 1.0
    rig.users_collection[0].objects.link(empty)
    empty.parent, empty.parent_type, empty.parent_bone = rig, 'BONE', bone
    if across is None:
        turn = Vector((0, 0, 1)).rotation_difference(along).to_matrix()
    else:
        across = (Vector(across) - Vector(across).dot(along) * along).normalized()
        turn = Matrix((across, along.cross(across), along)).transposed()
    stands = (Matrix.Translation((start + end) / 2) @ turn.to_4x4() @
              Matrix.Diagonal((radius, deep, (end - start).length / 2, 1)))

    # From the bone at rest, and not as a clip has it now: what a bone carries hangs from its tail.
    held = rig.data.bones[bone]
    empty.matrix_basis = (held.matrix_local @ Matrix.Translation((0, held.length, 0))).inverted() @ stands
    if rod:
        empty[ROD] = rod
    return empty


class Standing:
    # A rod as the game has it (Animation::Rod), in the world, the body at rest.
    def __init__(self, bone, stands, rod):
        self.bone, self.over = bone, bool(rod.get('over', False))
        turn = np.array(stands.to_3x3())
        sizes = np.maximum(np.linalg.norm(turn, axis=0), 1e-9)
        self.ways = turn / sizes
        sections = np.outer(1 + np.array((-1, 1)) * rod.get('taper', 0.0), sizes[:2])
        self.radii = sections.min(1) * rod.get('round', 1.0)
        self.sections = sections - self.radii[:, None]
        halves = np.maximum(sizes[2] - self.radii, 0)
        middle = np.array(stands.translation)
        self.start, self.end = middle - halves[0] * self.ways[:, 2], middle + halves[1] * self.ways[:, 2]

    def outside(self, places):
        # How far outside it each place is, less than 0 within it.
        local = (places - self.start) @ self.ways
        length = max(np.linalg.norm(self.end - self.start), 1e-9)
        along = np.clip(local[:, 2], 0, length)
        share = (along / length)[:, None]
        past = np.abs(local[:, :2]) - ((1 - share) * self.sections[0] + share * self.sections[1])
        beyond = np.abs(local[:, 2] - along)
        inside = (past <= 0).all(1) & (beyond <= 0)
        away = np.sqrt((np.maximum(past, 0) ** 2).sum(1) + beyond ** 2)
        return np.where(inside, past.max(1), away) - ((1 - share) * self.radii[0] + share * self.radii[1])[:, 0]


def rods_of(rig):
    # Each rod on the skeleton.
    rods = []
    for empty in bpy.data.objects:
        if not empty.name.startswith(CAPSULE) or empty.parent != rig or empty.parent_type != 'BONE' or empty.type != 'EMPTY':
            continue
        bone = rig.data.bones.get(empty.parent_bone)
        if bone is not None:
            stands = (rig.matrix_world @ bone.matrix_local @ Matrix.Translation((0, bone.length, 0)) @
                      empty.matrix_parent_inverse @ empty.matrix_basis)
            rods.append(Standing(bone.name, stands, empty.get(ROD, {})))
    return rods


def outside(rods, places):
    # How far outside the nearest rod each place is, less than 0 within one, and which that is.
    away = np.array([rod.outside(places) for rod in rods])
    return away.min(0), away.argmin(0)


def parts_of(body):
    # Places all over each bone's part of the body, in the armature's space: what follows it the most, and the small parts
    # that hang from it, as a hand has its fingers.
    rig = rig_of(body)
    bones = bones_of(rig)
    weights = weights_of(body, bones)
    into = np.array(rig.matrix_world.inverted())
    places = places_of(body) @ into[:3, :3].T + into[:3, 3]
    _, corners = tree_of(body)
    most = np.where(weights.any(1), weights.argmax(1), -1)[corners]
    parts = {}
    for index, bone in enumerate(bones):
        ends = places[corners[(most == index).sum(1) >= 2]]
        if len(ends):
            across = max(np.linalg.norm(np.ptp(ends.reshape(-1, 3), axis=0)) / 40, DENSE)
            found = []
            for one, two, three in ends:
                count = max(math.ceil(max(np.linalg.norm(two - one), np.linalg.norm(three - one)) / across), 1)
                shares = np.array([(a, b) for a in range(count + 1) for b in range(count + 1 - a)]) / count
                found.append(one + shares @ np.array((two - one, three - one)))
            parts[bone] = np.concatenate(found)
    for bone in reversed([each.name for each in rig.data.bones]):
        above = rig.data.bones[bone].parent
        if bone in parts and above is not None and above.name in parts and np.ptp(parts[bone], axis=0).max() < SMALL:
            parts[above.name] = np.concatenate((parts[above.name], parts.pop(bone)))
    return parts


def fit_rod(rig, bone, part, over=False):
    # The rod that is most nearly a bone's part of the body and has all of it but a little inside: turned about the bone, as
    # much wider at one end and as round as makes it the smallest.
    held = rig.data.bones[bone]
    along = held.tail_local - held.head_local
    length, way = along.length, np.array(along.normalized())
    aside = np.array(held.matrix_local.col[0].xyz.normalized())
    head, other = np.array(held.head_local), np.cross(way, aside)
    part = part[::max(len(part) // PLACES, 1)]
    heights = (part - head) @ way
    low, high = np.percentile(heights, (100 - WITHIN, WITHIN))
    middles = np.clip(2 * (heights - low) / max(high - low, 1e-6) - 1, -1, 1)
    slices = min(max(round((high - low) / SLICE), 1), 8)
    which = np.minimum(((middles + 1) / 2 * slices).astype(int), slices - 1)
    best = None
    for angle in np.arange(0, math.pi / 2, TURN):
        ways = np.array((math.cos(angle) * aside + math.sin(angle) * other, math.cos(angle) * other - math.sin(angle) * aside))
        flat = (part - head) @ ways.T

        # The line its middle goes along, straight for a part of one slice.
        found = [(middles[which == each].mean(), np.percentile(flat[which == each], (100 - WITHIN, WITHIN), axis=0).mean(0))
                 for each in range(slices) if (which == each).sum() > 2]
        at, centres = np.array([each[0] for each in found]), np.array([each[1] for each in found])
        lean, base = np.polyfit(at, centres, 1) if len(found) > 1 else (np.zeros(2), centres[0])
        flat = np.abs(flat - base - middles[:, None] * lean)
        for taper in TAPERS:
            wider = 1 + taper * middles
            size = np.percentile(flat / wider[:, None], WITHIN, axis=0)
            for corners in ROUNDS:
                radius = corners * size.min()
                past = flat / wider[:, None] - size + radius
                out = np.linalg.norm(np.maximum(past, 0), axis=1) + np.minimum(past.max(1), 0) - radius
                grown = size + max(np.percentile(out, WITHIN), 0)
                area = (4 * grown.prod() - (4 - math.pi) * (corners * grown.min()) ** 2) * (1 + taper * taper / 3)
                if best is None or area < best[0]:
                    best = area, ways, base, lean, float(taper), float(corners), np.maximum(grown, THIN)
    _, ways, base, lean, taper, corners, size = best

    def places(at):
        # On the line its middle goes along, by the way along the bone.
        return head + at * way + (base + (2 * (at - low) / max(high - low, 1e-6) - 1) * lean) @ ways

    # Where the part above or below goes on from the bone's end, both rods go to it, and cover what is between the two.
    nearby = [each.head_local for each in held.children]
    nearby += [held.parent.head_local, held.parent.tail_local] if held.parent is not None else []
    joined = any((each - held.head_local).length < MEETS for each in nearby)
    goes_on = any((each.head_local - held.tail_local).length < MEETS for each in held.children)
    ends = [size.min() * corners * (1 + each * taper) for each in (-1, 1)]
    start, end = low + ends[0], high - ends[1]
    start = min(start, 0.0) if joined and low < length / 2 else start
    end = max(end, length) if goes_on and high > length / 2 else end
    if start > end:
        start = end = (start + end) / 2
    rod = {name: value for name, value, usual in (
        ('round', round(corners, 3), 1.0), ('taper', round(taper, 3), 0.0), ('over', over, False)) if value != usual}
    return add_capsule(rig, bone, places(start), places(end), float(size[0]), None, float(size[1]), ways[0], rod)


def beneath(held, bones):
    # Which of the bones what hangs free of a garment follows, whose parts of the body it so lies on.
    free = np.array(loose_of(held))
    return free @ weights_of(held, bones) > FOLLOWED * free.sum()


def add_rods(thing, body):
    # A rod for each bone that has none whose part of the body the cloth lies on or may come to, as a hem comes to a foot when
    # he sits, and one that goes over it for each that comes down beside it from above, as a hand does and the arm above it.
    # Returns what to say of them.
    rig = rig_of(body)
    bones = bones_of(rig)
    held = simulated_of(thing)
    worn = {bone for bone, is_worn in zip(bones, beneath(held, bones)) if is_worn}
    heights = places_of(held)[np.array(loose_of(held)) > 0][:, 2]
    have = {rod.bone for rod in rods_of(rig)}
    made, parts = [], parts_of(body)
    for bone, part in parts.items():
        above = [each.name for each in (rig.data.bones[bone], *rig.data.bones[bone].parent_recursive)]
        chain = list(itertools.takewhile(lambda each: each not in worn, above))
        tall = (part @ np.array(rig.matrix_world.to_3x3()).T + np.array(rig.matrix_world.translation))[:, 2]
        if (bone in have or not len(heights) or tall.min() > heights.max() or
                tall.max() < heights.min() - held.jettison_garment.reach):
            continue
        starts = max(((rig.matrix_world @ rig.data.bones[each].head_local).z for each in chain), default=-math.inf)
        made.append(fit_rod(rig, bone, part, bool(starts > heights.max())))
    for rod in made:
        lengthen(rig, rod, parts[rod.parent_bone])
    return say_rods(rig, made, parts)


def past_rods(rig, part):
    # How far a bone's part of the body stands out past all the rods there are.
    turn = np.array(rig.matrix_world)
    return np.percentile(outside(rods_of(rig), part @ turn[:3, :3].T + turn[:3, 3])[0], WITHIN)


def lengthen(rig, rod, part):
    # A hip is squarer than its rod's round end, and stands out between it and the rod above: the near end goes on while
    # that covers more.
    past = past_rods(rig, part)
    while past > SLIGHT:
        was = rod.matrix_basis.copy()
        along = was.col[2].xyz
        rod.matrix_basis = (Matrix.Translation(-DENSE / 2 * along.normalized()) @ was @
                            Matrix.Diagonal((1, 1, 1 + DENSE / 2 / along.length, 1)))
        now = past_rods(rig, part)
        if now > past - SLIGHT / 10:
            rod.matrix_basis = was
            return
        past = now


def say_rods(rig, made, parts):
    # And how far what they are fitted to stands out past all there are.
    if not made:
        return ['no rods added']
    past = {empty.parent_bone: past_rods(rig, parts[empty.parent_bone]) for empty in made}
    bone = max(past, key=past.get)
    return [f"{len(made)} rods added; the body stands out past them by {max(1000 * past[bone], 0):.0f} mm at most, on '{bone}'"]


def cover(thing, body):
    # Marks what of the body is under the garment where that is held to it, but for what is near its edges, so that the game
    # does not draw it: skin is seen through cloth that lies on it.
    drawn = thing
    tree, corners = tree_of(drawn)
    held = simulated_of(thing)
    free = np.array(loose_of(held))
    if held != drawn:
        other, ends = tree_of(held)
        free, _ = on_surface((other, places_of(held)), ends, places_of(drawn), free[:, None])
        free = free[:, 0]
    normals = normals_of(body)
    covered = np.zeros(len(body.data.vertices))
    for index, place in enumerate(places_of(body)):
        way = Vector(normals[index])
        _, _, face, _ = tree.ray_cast(Vector(place) - way * SEAM, way, COVER)
        covered[index] = face is not None and free[corners[face]].max() <= 0
    edges = edges_of(body.data)
    kept = covered.copy()
    np.minimum.at(kept, edges[:, 0], covered[edges[:, 1]])
    np.minimum.at(kept, edges[:, 1], covered[edges[:, 0]])
    set_weights(body, COVERED + thing.name, kept)
    return int(kept.sum())


def make(thing, body=None, given=None, spacing=SPACING, pattern=''):
    # A garment of a mesh, whichever tool cut it. What is there already is left as it is, painted or not, so that it may be
    # run again. Returns what it did.
    garment = thing.jettison_garment
    body = body or body_of(thing)
    if body is None:
        raise ClothesError('there is nobody to wear it: a body with an Armature modifier has to be in the scene')
    said = []
    if not is_garment(thing):
        garment.worn = True
    if pattern and pattern in thing.data.uv_layers:
        garment.pattern = pattern
    if sewn := close_seams(thing):
        said.append(f'{sewn} vertices sewn')
    wear(thing, body)
    if taken := take_weights(thing, body, every=False):
        said.append(f"weights of {taken} vertices from '{body.name}'")
    if given is not None and garment.simulated is None:
        follow(thing, given)
    elif garment.simulated is None and mean_edge(thing) < FINE * spacing:
        made = make_simulated(thing, spacing)
        said.append(f"'{made.name}' made to be simulated, of {len(made.data.vertices)} vertices")
    held = simulated_of(thing)
    if held != thing:
        close_seams(held)
        wear(held, body)
        take_weights(held, body, every=False)
    if LOOSE not in held.vertex_groups:
        start_loose(held)
        said.append('its looseness started, to be painted')
    if not rods_of(rig_of(body)):
        said += add_rods(thing, body)
    if COVERED + thing.name not in body.vertex_groups:
        said.append(f'{cover(thing, body)} vertices of the skin covered')
    return said


# --- What is wrong. ---


def at(place):
    return '({:.3f}, {:.3f}, {:.3f})'.format(*place)


def pieces_of(places, edges):
    # Which piece of cloth each vertex is of, those at one place being one, as the game has them.
    _, same = np.unique(places.astype(np.float32), axis=0, return_inverse=True)
    piece = np.arange(same.max() + 1)
    ends = same.reshape(-1)[edges]
    while True:
        least = np.minimum(piece[ends[:, 0]], piece[ends[:, 1]])
        after = piece.copy()
        np.minimum.at(after, ends[:, 0], least)
        np.minimum.at(after, ends[:, 1], least)
        after = after[after]
        if (after == piece).all():
            return piece[same.reshape(-1)]
        piece = after


def problems_of(thing):
    # What is wrong with a garment that is simulated, each with whether the cook refuses it, and where.
    found = []

    def say(refused, text, place=None):
        found.append((bool(refused), text, None if place is None else tuple(float(each) for each in place), thing.name))

    name = f"'{thing.name}'"
    places, free = places_of(thing), np.array(loose_of(thing))
    if not len(places) or not len(thing.data.polygons):
        say(True, f'{name} has no triangles')
        return found
    longest = np.ptp(places, axis=0).max()
    if not SMALLEST <= longest <= LARGEST:
        say(True, f'{name} is {longest:.4g} m at its longest, and a garment is from {SMALLEST} to {LARGEST} m: '
                  'it is at another scale, so scale it and apply that (Object, Apply, Scale)')
        return found
    rig = rig_of(thing)
    if rig is None:
        say(True, f'{name} is on no skeleton, so nothing wears it: Take Weights from the Body')
        return found
    bare = np.flatnonzero(weights_of(thing, bones_of(rig)).sum(1) <= 0)
    if len(bare):
        say(True, f'{name} has {len(bare)} vertices with no weights to a bone, one at {at(places[bare[0]])}: '
                  'Take Weights from the Body', places[bare[0]])
    if not (free > 0).any():
        say(True, f'{name} is held everywhere, so there is nothing to simulate: paint some of it above 0 (Paint How Free)')
        return found
    if (free > 0).sum() > MOST_FREE:
        say(True, f'{name} has {(free > 0).sum()} free vertices, too many to simulate, at most {MOST_FREE}: '
                  'Make the Simulated Mesh')
    edges = edges_of(thing.data)
    piece = pieces_of(places, edges)
    held = np.zeros(piece.max() + 1, bool)
    held[piece[free <= 0]] = True
    # A vertex of no face is not in the file.
    used = np.zeros(len(places), bool)
    used[np.concatenate([face.vertices[:] for face in thing.data.polygons])] = True
    lost = np.flatnonzero(~held[piece] & used)
    if len(lost):
        say(True, f'{name} has a piece at {at(places[lost[0]])} that is free and that nothing holds: '
                  'Close the Seams, or paint some of it 0', places[lost[0]])
    mesh = bmesh.new()
    mesh.from_mesh(thing.data)
    rim = [each.index for each in mesh.verts if each.is_boundary]
    beside = {(min(a, b), max(a, b)) for a, b in edges.tolist()}
    mesh.free()
    near = KDTree(len(rim))
    for index in rim:
        near.insert(places[index], index)
    near.balance()
    for one, other, _ in ((one, *each[1:]) for one in rim for each in near.find_range(places[one], OPEN_SEAM)):
        if one < other and (one, other) not in beside:
            # Those at one place are one to the game.
            if (places[one].astype(np.float32) != places[other].astype(np.float32)).any():
                say(False, f'{name} has a seam left open at {at(places[one])}, which will part as it moves: '
                           'Close the Seams', places[one])
                break
    pattern = thing.jettison_garment.pattern
    if pattern and pattern not in thing.data.uv_layers:
        say(True, f"{name} has no UV map '{pattern}' for its pattern: choose another, or none")
    elif pattern:
        try:
            _, ratio, place = pattern_scale(thing, pattern)
            if not 1 / FULLNESS <= ratio <= FULLNESS:
                say(True, f"{name} is {ratio:.2f} times as long on its pattern '{pattern}' as it is drawn at {at(place)}, "
                          f'and at most {FULLNESS:g} is meant: choose the UV map that is the flat pattern, or none', place)
        except ClothesError as error:
            say(True, str(error))
    for other in followers():
        if other.jettison_garment.simulated != thing:
            continue
        if rig_of(other) != rig:
            say(True, f"'{other.name}' follows {name} and is on another skeleton: Take Weights from the Body")
        tree, _ = tree_of(thing)
        away = np.array([tree.find_nearest(Vector(place))[3] for place in places_of(other)])
        if away.max() > FURTHEST_FOLLOWED:
            place = places_of(other)[away.argmax()]
            say(True, f"'{other.name}' is {away.max():.2f} m from {name}, which it follows, at {at(place)}: "
                      'Make the Simulated Mesh', place)
    rods = rods_of(rig)
    if not rods:
        say(False, f'{name} has no body to lie on, so it will hang through its wearer: Add the Rods')
        return found
    # What goes over it is left out: a coat is often cut around the hands.
    rods = [rod for rod in rods if not rod.over]
    if not rods:
        return found
    deep, which = outside(rods, places)
    deep[free <= 0] = np.inf
    worst = deep.argmin()
    if deep[worst] < -INSIDE:
        burst = deep[worst] < -DEEP_INSIDE
        say(burst, f"{name} starts {-100 * deep[worst]:.0f} cm inside the rod on '{rods[which[worst]].bone}' at "
                   f"{at(places[worst])}, and {'would burst' if burst else 'will be pushed'} out of it: move the cloth off "
                   'the body there, or make the rod narrower', places[worst])
    body = body_of(thing)
    if body is not None:
        stands = places_of(body)
        past, which = outside(rods, stands)

        # A hand that hangs inside a coat at rest is none of what it lies on.
        bones = bones_of(rig)
        past[~beneath(thing, bones)[weights_of(body, bones).argmax(1)]] = 0
        tree, corners = tree_of(thing)
        for index in np.argsort(-past):
            if past[index] <= PAST_RODS:
                break
            on, normal, face, _ = tree.find_nearest(Vector(stands[index]), BENEATH)
            if on is not None and free[corners[face]].max() > 0 and (Vector(stands[index]) - on).dot(normal) < 0:
                say(False, f"{name} is over a body that stands {100 * past[index]:.0f} cm out past its rods at "
                           f"{at(stands[index])}, where it will sink in: widen the rod on '{rods[which[index]].bone}', or add "
                           'one', stands[index])
                break
    return found


def check():
    # What is wrong with every garment, the worst first; the scene keeps it for the panel.
    found = [each for thing in garments() for each in problems_of(thing)]
    for thing in followers():
        if not thing.jettison_garment.simulated.jettison_garment.worn:
            found.append((True, f"'{thing.name}' follows '{thing.jettison_garment.simulated.name}', which is no garment: "
                                'mark that one Garment', None, thing.name))
    found.sort(key=lambda each: not each[0])
    kept = bpy.context.scene.jettison_problems
    kept.clear()
    for refused, text, place, name in found:
        problem = kept.add()
        problem.refused, problem.text, problem.thing, problem.placed = refused, text, name, place is not None
        problem.place = place or (0, 0, 0)
    return found


# --- From files. ---


def plain(thing):
    # The mesh as it is drawn now, in the world, and nothing else of the object.
    graph = bpy.context.evaluated_depsgraph_get()
    mesh = bpy.data.meshes.new_from_object(thing.evaluated_get(graph), preserve_all_data_layers=True, depsgraph=graph)
    mesh.transform(thing.matrix_world)
    if thing.matrix_world.determinant() < 0:
        mesh.flip_normals()

    # Weights to a skeleton that is left behind would be read as those of the groups made next.
    whole = bmesh.new()
    whole.from_mesh(mesh)
    for layer in list(whole.verts.layers.deform.values()):
        whole.verts.layers.deform.remove(layer)
    whole.to_mesh(mesh)
    whole.free()
    return mesh


def right_size(mesh):
    # What an exporter's units make a hundred or a thousand times too large or small, put right. Returns by how much.
    places = np.empty(len(mesh.vertices) * 3)
    mesh.vertices.foreach_get('co', places)
    longest = np.ptp(places.reshape(-1, 3), axis=0).max() if len(places) else 0.0
    if longest <= 0 or SMALLEST <= longest <= LARGEST:
        return 1.0
    for factor in (0.01, 100.0, 0.001, 1000.0, 0.1, 10.0):
        if 2 * SMALLEST <= longest * factor <= LARGEST / 3:
            mesh.transform(Matrix.Scale(factor, 4))
            return factor
    return 1.0


def is_named(name, among):
    return any(each in name.lower() for each in among)


def bring_in(path):
    # The garment a file has, its pieces one mesh; and the coarse mesh that came to be simulated for it, or none. Returns
    # them, the name of the UV map that is its pattern, and what was done.
    stem, ending = os.path.splitext(os.path.basename(path))
    kind = FILES.get(ending.lower())
    if kind is None:
        raise ClothesError(f"'{path}' is of no kind that is read: {', '.join(FILES)}")
    if not os.path.exists(path):
        raise ClothesError(f"'{path}' is not there")
    before = set(bpy.data.objects)
    try:
        if kind == 'usd':
            bpy.ops.wm.usd_import(filepath=path)
        elif kind == 'fbx':
            bpy.ops.wm.fbx_import(filepath=path)
        elif kind == 'obj':
            bpy.ops.wm.obj_import(filepath=path)
        else:
            bpy.ops.wm.alembic_import(filepath=path, as_background_job=False)
    except RuntimeError as error:
        raise ClothesError(f"'{path}' was not read: {error}") from error
    bpy.context.view_layer.update()
    came = [thing for thing in bpy.data.objects if thing not in before]
    meshes = [thing for thing in came if thing.type == 'MESH' and len(thing.data.polygons)]
    if not meshes:
        for thing in came:
            bpy.data.objects.remove(thing)
        raise ClothesError(f"'{path}' has no mesh with faces in it")
    coarse = [thing for thing in meshes if is_named(thing.name, MARVELOUS_SIMULATED)]
    if len(coarse) == len(meshes):
        coarse = []

    def joined(parts, name):
        whole = [bpy.data.objects.new(name, plain(part)) for part in parts]
        for each in whole:
            bpy.context.scene.collection.objects.link(each)
        if len(whole) > 1:
            with bpy.context.temp_override(
                    active_object=whole[0], object=whole[0], selected_objects=whole, selected_editable_objects=whole):
                bpy.ops.object.join()
        whole[0].name = whole[0].data.name = name
        return whole[0]

    garment = joined([thing for thing in meshes if thing not in coarse], stem)
    given = joined(coarse, f'{stem}-cloth') if coarse else None
    for thing in came:
        bpy.data.objects.remove(thing)
    said = []
    factor = right_size(garment.data)
    if factor != 1:
        said.append(f'scaled by {factor:g}, as it came at another scale')
        if given is not None:
            given.data.transform(Matrix.Scale(factor, 4))
    pattern = next((
        layer.name for thing in (given, garment) if thing is not None for layer in thing.data.uv_layers
        if is_named(layer.name, MARVELOUS_PATTERN)), '')
    bpy.context.view_layer.update()
    return garment, given, pattern, said


# --- The operators and the panel. ---


class ClothesOperator:
    # An operator that says what is wrong and leaves everything as it was.
    bl_options = {'REGISTER', 'UNDO'}

    def execute(self, context):
        try:
            if context.mode != 'OBJECT':
                bpy.ops.object.mode_set(mode='OBJECT')
            for note in self.run(context) or ():
                self.report({'INFO'}, note)
            return {'FINISHED'}
        except ClothesError as error:
            self.report({'ERROR'}, str(error))
            return {'CANCELLED'}

    @classmethod
    def poll(cls, context):
        return context.object is not None and context.object.type == 'MESH'

    @staticmethod
    def finished(context):
        # The garment of the active object, whichever of its two meshes that is.
        thing = context.object
        return next((each for each in followers() if each.jettison_garment.simulated == thing), thing)

    def body(self, thing):
        body = body_of(thing)
        if body is None:
            raise ClothesError('there is nobody to wear it: a body with an Armature modifier has to be in the scene')
        return body


def tell(operator):
    for refused, text, _, _ in check():
        operator.report({'WARNING'}, ('The game would refuse it: ' if refused else '') + text)


class CLOTHES_OT_make(ClothesOperator, bpy.types.Operator):
    bl_idname = 'clothes.make'
    bl_label = 'Make a Garment'
    bl_description = ('Makes a garment of the active mesh: sews its seams, takes its weights from the body, makes the mesh to '
                      'be simulated, starts its looseness, stands rods on the bones and hides the skin beneath. What is there '
                      'already is kept. A second mesh selected is the one to be simulated')

    def run(self, context):
        thing = self.finished(context)
        others = [each for each in context.selected_objects
                  if each.type == 'MESH' and each != thing and not is_body(None, each) and not is_garment(each)]
        said = make(thing, given=others[0] if others else None)
        tell(self)
        return said


class CLOTHES_OT_import(ClothesOperator, bpy.types.Operator, ImportHelper):
    bl_idname = 'clothes.import_file'
    bl_label = 'Bring in a Garment'
    bl_description = 'Brings in a garment from a USD, FBX, OBJ or Alembic file, and makes a garment of it'

    filter_glob: bpy.props.StringProperty(default=';'.join(f'*{each}' for each in FILES), options={'HIDDEN'})

    @classmethod
    def poll(cls, context):
        return True

    def run(self, context):
        thing, given, pattern, said = bring_in(self.filepath)
        for each in context.selected_objects:
            each.select_set(False)
        thing.select_set(True)
        context.view_layer.objects.active = thing
        if body_of(thing) is None:
            return [*said, 'There is nobody here to wear it, so it is a mesh yet: Make a Garment when there is']
        if given is not None and pattern in given.data.uv_layers:
            given.jettison_garment.pattern = pattern
        said += make(thing, given=given, pattern=pattern)
        tell(self)
        return said


class CLOTHES_OT_seams(ClothesOperator, bpy.types.Operator):
    bl_idname = 'clothes.close_seams'
    bl_label = 'Close the Seams'
    bl_description = 'Sews the edges of the cloth that meet and are not joined'

    distance: bpy.props.FloatProperty(
        name='Within', description='How far apart they may be', subtype='DISTANCE', min=0.0, soft_max=0.01, default=SEAM, precision=4)

    def run(self, context):
        thing = self.finished(context)
        return [f'{sum(close_seams(each, self.distance) for each in {thing, simulated_of(thing)})} vertices sewn']


class CLOTHES_OT_weights(ClothesOperator, bpy.types.Operator):
    bl_idname = 'clothes.take_weights'
    bl_label = 'Take Weights from the Body'
    bl_description = "Gives every vertex the weights the body has where it is nearest, in place of the ones it has"

    def run(self, context):
        thing = self.finished(context)
        body = self.body(thing)
        for each in {thing, simulated_of(thing)}:
            wear(each, body)
            take_weights(each, body)
        return [f"weights taken from '{body.name}'"]


class CLOTHES_OT_loose(ClothesOperator, bpy.types.Operator):
    bl_idname = 'clothes.start_loose'
    bl_label = 'Start Its Looseness Again'
    bl_description = 'Paints how free it is anew: held above a height, and looser below it. What was painted goes'

    above: bpy.props.FloatProperty(
        name='Held Above', description='The height it is held above; 0 for two fifths down it', subtype='DISTANCE', min=0.0)
    over: bpy.props.FloatProperty(
        name='Free After', description='How far below that it is wholly free; 0 for most of the way', subtype='DISTANCE', min=0.0)

    def run(self, context):
        start_loose(simulated_of(self.finished(context)), self.above, self.over)


class CLOTHES_OT_paint(ClothesOperator, bpy.types.Operator):
    bl_idname = 'clothes.paint_loose'
    bl_label = 'Paint How Free'
    bl_description = 'Weight Paint on what is simulated: 0 is held to the skin, 1 may go the whole reach'

    def run(self, context):
        held = simulated_of(self.finished(context))
        if LOOSE not in held.vertex_groups:
            start_loose(held)
        held.hide_set(False)
        for each in context.selected_objects:
            each.select_set(False)
        held.select_set(True)
        context.view_layer.objects.active = held
        held.vertex_groups.active = held.vertex_groups[LOOSE]
        bpy.ops.object.mode_set(mode='WEIGHT_PAINT')


class CLOTHES_OT_simulated(ClothesOperator, bpy.types.Operator):
    bl_idname = 'clothes.make_simulated'
    bl_label = 'Make the Simulated Mesh'
    bl_description = ('Makes the coarse mesh that is simulated, which the finished one follows, anew. What was painted is '
                      'carried over')

    spacing: bpy.props.FloatProperty(
        name='Spacing', description='How far apart its vertices are', subtype='DISTANCE', min=0.01, soft_max=0.1, default=SPACING)

    def run(self, context):
        thing = self.finished(context)
        body = self.body(thing)
        had = simulated_of(thing).jettison_garment
        cloth, reach, pattern = had.cloth, had.reach, had.pattern
        made = make_simulated(thing, self.spacing)
        own = made.jettison_garment
        own.cloth, own.reach, own.pattern = cloth, reach, pattern
        wear(made, body)
        take_weights(made, body, every=False)
        if LOOSE not in made.vertex_groups:
            start_loose(made)
        return [f"'{made.name}' has {len(made.data.vertices)} vertices"]


class CLOTHES_OT_rods(ClothesOperator, bpy.types.Operator):
    bl_idname = 'clothes.add_rods'
    bl_label = 'Add the Rods'
    bl_description = 'Stands a rod, fitted to the body, on each bone beneath the garment that has none, for it to lie on'

    def run(self, context):
        thing = self.finished(context)
        return add_rods(thing, self.body(thing))


class CLOTHES_OT_rod(ClothesOperator, bpy.types.Operator):
    bl_idname = 'clothes.add_rod'
    bl_label = 'Add a Rod'
    bl_description = 'Stands a rod, fitted to the body, on one bone'

    bone: bpy.props.StringProperty(name='Bone')
    over: bpy.props.BoolProperty(name='Over the Cloth', description='It hangs outside, as an arm beside a coat, and pushes it in')

    @classmethod
    def poll(cls, context):
        return context.object is not None and context.object.type in ('MESH', 'ARMATURE')

    def invoke(self, context, event):
        if context.active_pose_bone:
            self.bone = context.active_pose_bone.name
            return self.execute(context)
        return context.window_manager.invoke_props_dialog(self)

    def run(self, context):
        thing = context.object
        if thing.type == 'ARMATURE':
            bodies = [each for each in context.scene.objects if is_body(None, each) and rig_of(each) == thing]
            body = max(bodies, key=lambda each: len(each.data.vertices), default=None)
            if body is None:
                raise ClothesError(f"nothing is worn by '{thing.name}' to fit a rod to")
        else:
            body = self.body(self.finished(context))
        rig, parts = rig_of(body), parts_of(body)
        if self.bone not in parts:
            raise ClothesError(f"there is no bone '{self.bone}' with a part of the body to itself")
        return say_rods(rig, [fit_rod(rig, self.bone, parts[self.bone], self.over)], parts)


class CLOTHES_OT_cover(ClothesOperator, bpy.types.Operator):
    bl_idname = 'clothes.cover'
    bl_label = 'Hide the Skin Beneath'
    bl_description = ('Marks the skin under the garment where that is held to it, which the game then does not draw. It is a '
                      'vertex group of the body, to be painted, and the body itself stays whole')

    def run(self, context):
        thing = self.finished(context)
        return [f'{cover(thing, self.body(thing))} vertices of the skin covered']


class CLOTHES_OT_check(ClothesOperator, bpy.types.Operator):
    bl_idname = 'clothes.check'
    bl_label = 'Check the Garments'
    bl_description = 'Says what is wrong with every garment here, as the game would have it'

    @classmethod
    def poll(cls, context):
        return True

    def run(self, context):
        tell(self)
        return () if context.scene.jettison_problems else ['Nothing is wrong']


class CLOTHES_OT_go(ClothesOperator, bpy.types.Operator):
    bl_idname = 'clothes.go'
    bl_label = 'Show Where'
    bl_description = 'Puts the 3D cursor there and looks at it'

    index: bpy.props.IntProperty()

    @classmethod
    def poll(cls, context):
        return bool(context.scene.jettison_problems)

    def run(self, context):
        problem = context.scene.jettison_problems[self.index]
        context.scene.cursor.location = problem.place
        if context.area is not None and context.area.type == 'VIEW_3D':
            bpy.ops.view3d.view_center_cursor()


class CLOTHES_PT_clothes(bpy.types.Panel):
    bl_label = 'Clothes'
    bl_space_type = 'VIEW_3D'
    bl_region_type = 'UI'
    bl_category = 'Clothes'

    def draw(self, context):
        layout = self.layout
        layout.operator('clothes.import_file', icon='IMPORT')
        layout.operator('clothes.make', icon='MOD_CLOTH')
        thing = context.object
        if thing is not None and thing.type == 'MESH' and (is_garment(thing)):
            thing = ClothesOperator.finished(context)
            held = simulated_of(thing)
            own = held.jettison_garment
            column = layout.column(align=True)
            column.prop(own, 'cloth')
            column.prop(own, 'reach')
            column.prop(thing.jettison_garment, 'body')
            column.prop(thing.jettison_garment, 'simulated')
            column.prop_search(own, 'pattern', held.data, 'uv_layers', icon='UV')
            layout.operator('clothes.paint_loose', icon='WPAINT_HLT')
            column = layout.column(align=True)
            column.label(text='One part again')
            for name in ('close_seams', 'take_weights', 'make_simulated', 'start_loose', 'add_rods', 'add_rod', 'cover'):
                column.operator(f'clothes.{name}')
        layout.separator()
        layout.operator('clothes.check', icon='VIEWZOOM')
        for index, problem in enumerate(context.scene.jettison_problems):
            box = layout.box()
            # A label is one line, so the words are broken here.
            line = ''
            icon = 'ERROR' if problem.refused else 'INFO'
            for word in [*problem.text.split(), None]:
                if word is None or len(line) + len(word) > 38:
                    box.label(text=line, icon=icon)
                    line, icon = '', 'BLANK1'
                line += f'{word} ' if word else ''
            if problem.placed:
                box.operator('clothes.go', icon='CURSOR').index = index


# --- What the file has of it. ---


def forget():
    for mesh in bpy.data.meshes:
        for name in (FREE, PATTERN, HIDDEN):
            if name in mesh.attributes:
                mesh.attributes.remove(mesh.attributes[name])


def covered_of(thing):
    # Which vertices of a body the garments on it cover.
    names = [group.name for group in thing.vertex_groups
             if group.name.startswith(COVERED) and group.name[len(COVERED):] in bpy.data.objects]
    return (weights_of(thing, names) >= 0.5).any(1).astype(float) if names else None


class glTF2ExportUserExtension:
    # What the game would refuse is not exported: the exporter stops, and says why.
    is_critical = True

    def pre_export_hook(self, export_settings):
        # What the exporter is to find on a garment's mesh, until it is done.
        forget()
        worn = garments()
        refused = [text for is_refused, text, _, _ in check() if is_refused]
        if refused:
            raise ClothesError('; '.join(refused))
        self.mine = set()

        def give(thing, name, kind, domain, field, values):
            thing.data.attributes.new(name, kind, domain).data.foreach_set(field, values)
            self.mine.add(name)

        for thing in worn:
            give(thing, FREE, 'FLOAT', 'POINT', 'value', loose_of(thing))
            if name := thing.jettison_garment.pattern:
                scale, *_ = pattern_scale(thing, name)
                flat = np.empty(len(thing.data.loops) * 2)
                thing.data.uv_layers[name].uv.foreach_get('vector', flat)
                give(thing, PATTERN, 'FLOAT2', 'CORNER', 'vector', scale * flat)
        for thing in bpy.data.objects:
            if thing.type == 'MESH' and (covered := covered_of(thing)) is not None and covered.any():
                give(thing, HIDDEN, 'FLOAT', 'POINT', 'value', covered)
        self.others = export_settings['gltf_attributes']
        if self.mine:
            export_settings['gltf_attributes'] = True

    def gather_node_hook(self, gltf2_node, blender_object, export_settings):
        # Whether or not the artist asked for custom properties.
        if blender_object is not None and blender_object.name.startswith(CAPSULE) and ROD in blender_object:
            extras = dict(gltf2_node.extras) if isinstance(gltf2_node.extras, dict) else {}
            gltf2_node.extras = extras | {ROD: blender_object[ROD].to_dict()}

    def gather_attribute_keep(self, attribute, export_settings):
        # An artist who did not ask for attributes gets a garment's alone.
        if not self.others and attribute.attr_name not in self.mine:
            attribute.keep = False

    def gather_mesh_hook(self, gltf2_mesh, blender_mesh, blender_object, vertex_groups, modifiers, materials, export_settings):
        if blender_object is None or blender_object.type != 'MESH':
            return
        self.leave_out(gltf2_mesh)
        garment = blender_object.jettison_garment
        if is_garment(blender_object):
            extras = dict(gltf2_mesh.extras) if isinstance(gltf2_mesh.extras, dict) else {}
            extras['garment'] = ({'cloth': garment.cloth, 'reach': round(garment.reach, 4)} if garment.simulated is None else
                                 {'follows': garment.simulated.data.name})
            gltf2_mesh.extras = extras

    @staticmethod
    def leave_out(gltf2_mesh):
        # The triangles of a body that are covered at every corner.
        for primitive in list(gltf2_mesh.primitives):
            covered = primitive.attributes.pop(HIDDEN, None)
            indices = primitive.indices
            # What Meshopt has packed already is left whole.
            if covered is None or indices is None or getattr(indices.buffer_view, 'extensions', None):
                continue
            covered = np.frombuffer(covered.buffer_view.data, np.float32) >= 0.5
            kind = {5121: np.uint8, 5123: np.uint16, 5125: np.uint32}[int(indices.component_type)]
            corners = np.frombuffer(indices.buffer_view.data, kind).reshape(-1, 3)
            kept = corners[~covered[corners].all(1)]
            if not len(kept) and len(gltf2_mesh.primitives) > 1:
                gltf2_mesh.primitives.remove(primitive)
            elif len(kept):
                indices.buffer_view.data, indices.count = kept.tobytes(), kept.size

    def post_export_hook(self, export_settings):
        forget()


CLASSES = (
    Garment, Problem, CLOTHES_OT_make, CLOTHES_OT_import, CLOTHES_OT_seams, CLOTHES_OT_weights, CLOTHES_OT_loose,
    CLOTHES_OT_paint, CLOTHES_OT_simulated, CLOTHES_OT_rods, CLOTHES_OT_rod, CLOTHES_OT_cover, CLOTHES_OT_check,
    CLOTHES_OT_go, CLOTHES_PT_clothes)


def register():
    for each in CLASSES:
        bpy.utils.register_class(each)
    bpy.types.Object.jettison_garment = bpy.props.PointerProperty(type=Garment)
    bpy.types.Scene.jettison_problems = bpy.props.CollectionProperty(type=Problem)


def unregister():
    del bpy.types.Object.jettison_garment, bpy.types.Scene.jettison_problems
    for each in reversed(CLASSES):
        bpy.utils.unregister_class(each)
