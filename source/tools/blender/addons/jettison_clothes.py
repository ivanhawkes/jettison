# A Blender add-on that makes garments of meshes (docs/characters.md, "Clothes"): it marks a mesh as one, has its
# looseness as a vertex group to paint, stands capsules on the bones for it to lie on, and writes all of it into what the
# glTF exporter exports, for the cook (Geometry::Garment says what is in the file).
import bpy
from mathutils import Matrix, Vector

bl_info = {
    'name': 'Jettison clothes',
    'description': 'Makes garments of meshes, which the game simulates as cloth',
    'category': 'Physics',
    'blender': (5, 3, 0),
}

# The vertex group that says how free a garment is, from 0, held to the skin, to 1, which may go its whole reach. It is a
# group, and not the attribute the file has, as Weight Paint paints groups.
LOOSE = 'Loose'

# As the file has them (Geometry::kFreeAttribute, kCapsuleNodePrefix, and Extras.h's names).
FREE = '_FREE'
CAPSULE = 'capsule-'


class Garment(bpy.types.PropertyGroup):
    # On the object of a garment's mesh.
    worn: bpy.props.BoolProperty(name='Garment', description='The game simulates this mesh as cloth')
    cloth: bpy.props.StringProperty(
        name='Cloth', description='What it is made of: the name of a cloths/<name>.cloth.yaml of the game', default='wool')
    reach: bpy.props.FloatProperty(
        name='Reach', description='How far the loosest of it may go from where the skin has it',
        subtype='DISTANCE', min=0.001, soft_max=2.0, default=0.6)


def loose_of(thing):
    # How free each vertex of the object's mesh is, by its group.
    group = thing.vertex_groups.get(LOOSE)
    free = [0.0] * len(thing.data.vertices)
    if group is not None:
        for vertex in thing.data.vertices:
            for each in vertex.groups:
                if each.group == group.index:
                    free[vertex.index] = each.weight
    return free


def add_capsule(rig, bone, start, end, radius, name=None):
    # A round-ended rod from start to end, in the armature's space, that the bone carries: an empty along its own Z, scaled
    # to the radius across and to half its whole length along.
    start, end = Vector(start), Vector(end)
    along = end - start
    empty = bpy.data.objects.new(CAPSULE + (name or bone), None)
    empty.empty_display_type = 'SPHERE'
    empty.empty_display_size = 1.0
    rig.users_collection[0].objects.link(empty)
    empty.parent, empty.parent_type, empty.parent_bone = rig, 'BONE', bone
    turn = Vector((0, 0, 1)).rotation_difference(along) if along.length > 0 else Matrix.Identity(3).to_quaternion()
    size = Matrix.Diagonal((radius, radius, along.length / 2 + radius, 1))
    stands = Matrix.Translation((start + end) / 2) @ turn.to_matrix().to_4x4() @ size

    # From the bone at rest, and not as a clip has it now: what a bone carries hangs from its tail.
    held = rig.data.bones[bone]
    empty.matrix_basis = (held.matrix_local @ Matrix.Translation((0, held.length, 0))).inverted() @ stands
    return empty


def garments():
    return [thing for thing in bpy.data.objects if thing.type == 'MESH' and thing.jettison_garment.worn]


def forget():
    for thing in garments():
        if FREE in thing.data.attributes:
            thing.data.attributes.remove(thing.data.attributes[FREE])


class glTF2ExportUserExtension:
    def pre_export_hook(self, export_settings):
        # What the exporter is to find on a garment's mesh, until it is done.
        forget()
        worn = garments()
        for thing in worn:
            thing.data.attributes.new(FREE, 'FLOAT', 'POINT').data.foreach_set('value', loose_of(thing))
        self.others = export_settings['gltf_attributes']
        if worn:
            export_settings['gltf_attributes'] = True

    def gather_attribute_keep(self, attribute, export_settings):
        # An artist who did not ask for attributes gets a garment's alone.
        if not self.others and attribute.attr_name != FREE:
            attribute.keep = False

    def gather_mesh_hook(self, gltf2_mesh, blender_mesh, blender_object, vertex_groups, modifiers, materials, export_settings):
        if blender_object is not None and blender_object.type == 'MESH' and blender_object.jettison_garment.worn:
            garment = blender_object.jettison_garment
            extras = dict(gltf2_mesh.extras) if isinstance(gltf2_mesh.extras, dict) else {}
            extras['garment'] = {'cloth': garment.cloth, 'reach': round(garment.reach, 4)}
            gltf2_mesh.extras = extras

    def post_export_hook(self, export_settings):
        forget()


def register():
    bpy.utils.register_class(Garment)
    bpy.types.Object.jettison_garment = bpy.props.PointerProperty(type=Garment)


def unregister():
    del bpy.types.Object.jettison_garment
    bpy.utils.unregister_class(Garment)
