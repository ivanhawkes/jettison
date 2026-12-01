# A Blender add-on that makes the glTF export mean what Blender draws, for the cook (docs/rendering.md,
# "The principled parameters"). On each material the exporter gathers it:
#
# - adds the Principled BSDF's Subsurface Weight, Radius and Scale to the material's extras under the
#   names the cook reads (Geometry::GltfFile::Subsurface), which the exporter writes none of, and over
#   them a custom property of that name set by hand on the material, read from the material itself so
#   it wins whether the exporter's Custom Properties option is on or off;
# - converts the anisotropy: Blender's Anisotropic stretches the roughness along the tangent and narrows
#   it across, glTF's anisotropyStrength only stretches it along, and the exporter copies the one into
#   the other, so the roughness and the strength are written as the glTF pair that draws Blender's lobe;
# - converts the volume's absorption: Blender's Volume Absorption lets through exp(-(1 - colour) *
#   density * distance), glTF's attenuation colour^(distance / attenuationDistance), and the exporter
#   writes the colour and 1 / density, so the colour is written as exp(-(1 - colour)).
#
# glTF has one roughness for reflection and transmission, where Cycles keeps the plain roughness for
# transmission, so a material with both anisotropy and transmission has its transmission blur sharpened;
# the add-on warns of it and exports it so (docs/decisions.md, the anisotropy entry).
#
# Values from a texture are left as the exporter wrote them: a map has no constant to convert. Nothing
# is written to the .blend, and the exporter's Custom Properties option does not need to be on. How to
# install and use it is in docs/characters.md, "Authoring in Blender".
import math

bl_info = {
    'name': 'Jettison glTF export',
    'description': "Exports the Principled BSDF's subsurface, anisotropy and absorption as Blender draws them",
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


def hand_set_extras(material):
    # {name: value} of the subsurface's custom properties set by hand on the material, an array as a
    # list; the cook refuses one malformed.
    found = {}
    for name in (WEIGHT, RADIUS, SCALE):
        if name in material:
            value = material[name]
            found[name] = value.to_list() if hasattr(value, 'to_list') else value
    return found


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


# Cycles' anisotropic roughness (intern/cycles/kernel/svm/closure.h): along the tangent alpha / aspect,
# across it alpha * aspect, where aspect = sqrt(1 - ANISOTROPY_ASPECT * Anisotropic).
ANISOTROPY_ASPECT = 0.9


def anisotropy(material):
    # (roughnessFactor, anisotropyStrength) of the glTF lobe equal to the node's, or None where the node
    # has no anisotropy or a texture drives it. glTF's roughness is across the tangent, alpha * aspect,
    # and its strength s stretches it to the length along: mix(across, 1, s^2) = alpha / aspect.
    node = principled_of(material)
    if node is None:
        return None
    roughness = node.inputs['Roughness']
    strength = node.inputs['Anisotropic']
    if roughness.is_linked or strength.is_linked or strength.default_value <= 0.0:
        return None
    alpha = roughness.default_value ** 2
    aspect = math.sqrt(1.0 - ANISOTROPY_ASPECT * min(strength.default_value, 1.0))
    across = alpha * aspect
    along = min(alpha / aspect, 1.0)
    stretch = (along - across) / (1.0 - across) if across < 1.0 else 0.0
    return math.sqrt(across), math.sqrt(max(stretch, 0.0))


def transmits(material):
    # Whether the material's Principled BSDF lets light through: a Transmission Weight above 0 or a map.
    node = principled_of(material)
    if node is None:
        return False
    weight = node.inputs['Transmission Weight']
    return weight.is_linked or weight.default_value > 0.0


def attenuation_color(material):
    # The colour glTF's Beer's law must have at the exporter's attenuationDistance, 1 / density, to let
    # through what the Volume Absorption on the material's output does, or None where it has none or a
    # texture drives it. Cycles takes the colour from 0 to 1.
    output = material.node_tree.get_output_node('ALL') if material.node_tree else None
    if output is None or not output.inputs['Volume'].links:
        return None
    node = output.inputs['Volume'].links[0].from_node
    if node.type != 'VOLUME_ABSORPTION' or node.inputs['Color'].is_linked:
        return None
    return [math.exp(-(1.0 - min(max(c, 0.0), 1.0))) for c in node.inputs['Color'].default_value[:3]]


class glTF2ExportUserExtension:
    def __init__(self):
        pass

    def gather_material_hook(self, gltf2_material, blender_material, export_settings):
        by_hand = hand_set_extras(blender_material)
        by_node = subsurface_extras(blender_material)
        if by_hand or by_node:
            extras = dict(gltf2_material.extras) if isinstance(gltf2_material.extras, dict) else {}
            extras.update(by_hand)
            for name, value in by_node.items():
                extras.setdefault(name, value)
            gltf2_material.extras = extras
        extensions = gltf2_material.extensions or {}
        lobe = anisotropy(blender_material)
        if lobe is not None and 'KHR_materials_anisotropy' in extensions:
            gltf2_material.pbr_metallic_roughness.roughness_factor = lobe[0]
            extensions['KHR_materials_anisotropy'].extension['anisotropyStrength'] = lobe[1]
            if transmits(blender_material):
                print(f"Jettison glTF export: material '{blender_material.name}' has anisotropy and "
                      'transmission; glTF shares one roughness, so its transmission is sharper than '
                      "Blender's")
        color = attenuation_color(blender_material)
        if color is not None and 'KHR_materials_volume' in extensions:
            extensions['KHR_materials_volume'].extension['attenuationColor'] = color


def register():
    pass


def unregister():
    pass
