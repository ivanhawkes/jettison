# A Blender add-on that carries a material's Principled BSDF subsurface into the glTF export, for
# the cook (docs/rendering.md, "The principled parameters"): Blender's exporter writes none of it, so
# on each material it gathers this adds the node's Subsurface Weight, Radius and Scale to the
# material's extras under the names the cook reads (Geometry::GltfFile::Subsurface), where the
# material has no custom property of that name, so one set by hand still wins. Nothing is written to
# the .blend, and the exporter's Custom Properties option does not need to be on. How to install and
# use it is in docs/characters.md, "Authoring in Blender".

bl_info = {
    'name': 'Jettison glTF subsurface',
    'description': "Exports the Principled BSDF's subsurface as the custom properties the cook reads",
    'category': 'Import-Export',
    'blender': (4, 2, 0),
}

# The names the cook reads, with Blender's defaults for the sockets (left out of the extras at them).
WEIGHT = 'subsurfaceWeight'
RADIUS = 'subsurfaceRadius'
SCALE = 'subsurfaceScale'


def principled_of(material):
    # The Principled BSDF the material's output takes its surface from, or None.
    if not material.use_nodes or material.node_tree is None:
        return None
    output = material.node_tree.get_output_node('ALL')
    if output is None or not output.inputs['Surface'].links:
        return None
    node = output.inputs['Surface'].links[0].from_node
    return node if node.type == 'BSDF_PRINCIPLED' else None


def subsurface_extras(material):
    # {name: value} for the material's node, empty where it has none or its weight is 0 or textured
    # (a texture has no constant to copy: the cook's skin takes one weight for the material).
    node = principled_of(material)
    if node is None:
        return {}
    weight = node.inputs['Subsurface Weight']
    if weight.is_linked or weight.default_value <= 0.0:
        return {}
    extras = {WEIGHT: float(weight.default_value)}
    radius = node.inputs['Subsurface Radius']
    if not radius.is_linked:
        extras[RADIUS] = [float(c) for c in radius.default_value]
    scale = node.inputs['Subsurface Scale']
    if not scale.is_linked:
        extras[SCALE] = float(scale.default_value)
    return extras


class glTF2ExportUserExtension:
    def __init__(self):
        pass

    def gather_material_hook(self, gltf2_material, blender_material, export_settings):
        found = subsurface_extras(blender_material)
        if not found:
            return
        extras = dict(gltf2_material.extras) if isinstance(gltf2_material.extras, dict) else {}
        for name, value in found.items():
            extras.setdefault(name, value)
        gltf2_material.extras = extras


def register():
    pass


def unregister():
    pass
