# Exports what Unreal's MetaHuman export leaves out of a character's materials (docs/characters.md,
# "Unreal's values beside an export"): the Subsurface Profiles, the skin, eye, teeth and lash materials'
# values, and the maps they draw with that the export has no file for. Written for Unreal Engine 5.8. Run
# it in Unreal's Output Log with the console set to Cmd, after each export of the character:
#
#   py "G:/projects/jettison/source/tools/unreal/export-materials.py" betty
#   py "G:/projects/jettison/source/tools/unreal/export-materials.py" betty "G:/projects/characters"
#
# The first argument is the character, whose Blueprint is /Game/MetaHumans/<name>/BP_<name>; the second is
# the root of the characters project, G:/projects/characters by default. It changes nothing in the Unreal
# project, and writes into <root>/<name>:
#
#   <name>.unreal.yaml      the values scripts/import-metahuman.sh takes, each set in place, so its comments
#                           and the values typed by hand stay; a value that has not changed is not touched
#   Unreal/Maps/            the maps, all PNG, named in the sidecar's maps section
#   Unreal/materials.json   every parameter of every material the character uses
#
# head.srmfAlpha is read off a material graph by eye, so it stays typed by hand.
import itertools
import json
import math
import os
import re
import struct
import sys
import tempfile
import zlib

import unreal

# The helpers the Unreal scripts share, beside this one.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from jettison_unreal import export, optional_property  # noqa: E402

DEFAULT_ROOT = 'G:/projects/characters'
CENTIMETRES_PER_METRE = 100.0

# The face's and body's material slots, as MetaHuman names them.
BODY = 'body_shader_shader'
HEAD = 'head_LOD1_shader_shader'
LEFT_EYE = 'eyeLeft_shader_shader'
RIGHT_EYE = 'eyeRight_shader_shader'
EYE_OCCLUSION = 'eyeshell_shader_shader'
TEAR_LINE = 'eyeEdge_shader_shader'
TEETH = 'teeth_shader_shader'
LASHES = 'eyelashes_HiLOD_shader_shader'

# Each profile's section of the sidecar, and the slot whose material uses it.
PROFILES = {'subsurfaceProfile': HEAD, 'teethProfile': TEETH, 'eyeProfile': LEFT_EYE}
PROFILE_COLOURS = {'meanFreePathColor': 'mean_free_path_color', 'surfaceAlbedo': 'surface_albedo',
                   'transmissionTintColor': 'transmission_tint_color'}
PROFILE_NUMBERS = {'worldUnitScale': 'world_unit_scale', 'roughness0': 'roughness0',
                   'roughness1': 'roughness1', 'lobeMix': 'lobe_mix', 'extinctionScale': 'extinction_scale',
                   'distanceScale': 'distance_scale', 'normalScale': 'normal_scale',
                   'scatteringDistribution': 'scattering_distribution', 'ior': 'ior'}

RINGS = [f'{side}{kind}_{value}' for kind in ('Blur', 'BlurBorder', 'Shadow', 'ShadowBorder')
         for side in ('Outer', 'Inner', 'Top', 'Bottom') for value in ('Radius', 'Hardness')]

# Each material's section of the sidecar: its slot, and its keys with Unreal's parameter for each.
SECTIONS = {
    'eyes': (LEFT_EYE, {
        'ior': 'IoR',
        'refractionDepthScale': 'Refraction Depth Scale',
        'corneaSize': 'Cornea Size',
        'corneaRoughness': 'Cornea Roughness',
        'irisConcavityPower': 'Iris Concavity Power',
        'irisConcavityScale': 'Iris Concavity Scale',
        'irisMaskSoftness': 'Iris Mask Softness',
        'irisMaskOffset': 'Iris Mask Offset',
        'irisScale': 'Iris Scale',
        'irisNormalStrength': 'Iris Normal Strength',
        'scleraNormalStrength': 'Sclera Normal Strength',
        'pupilDilation': 'Pupil Dilation',
        'pupilFeatherStrength': 'Pupil Feather Strength',
        'pupilFeatherSoftness': 'Pupil Feather Softness',
        'pupilFunnelNormalStrength': 'Pupil Funnel Normal Strength',
        'cornealLimbusSize': 'Corneal Limbus Size',
        'cornealLimbusSoftness': 'Corneal Limbus Softness',
        'cornealLimbusDensity': 'Corneal Limbus Density',
        'cornealLimbusColor': 'Corneal Limbus Color (Mult)',
        'limbalRingSize': 'Limbal Ring Size',
        'limbalRingSoftness': 'Limbal Ring Softness',
        'limbalRingColor': 'Limbal Ring Color (Mult)',
        'scleraTransmissionSpread': 'Sclera Transmission Spread',
        'scleraTransmissionColor': 'Sclera Transmission Color (Mult)',
        'causticsCompensationDepth': 'Caustics Compensation Depth',
        'causticsCompensationFresnelExponent': 'Caustics Compensation Fresnel Exponent',
        'causticsCompensationBasecolorMultiply': 'Caustics Compensation Basecolor Multiply',
    }),
    'eyeOcclusion': (EYE_OCCLUSION, {
        'blurSize': 'Blur Size',
        **{ring[0].lower() + ring[1:].replace('_', ''): ring for ring in RINGS},
        'shadowMultiply': 'ShadowMultiply',
        'blurColor': 'Blur color',
        'shadowTint': 'ShadowTint',
    }),
    'tearLine': (TEAR_LINE, {
        'metallic': 'Metallic',
        'fadeStart': 'FadeStart',
        'fadeEnd': 'FadeEnd',
        'opacity': 'Opacity',
        'depthOffset': 'DepthOffset',
    }),
    'teeth': (TEETH, {
        'mouthOcclusionAmount': 'Mouth Occlusion Amount',
        'dimReflectionsInfluence': 'Dim Reflections Influence',
        'dimReflectionsRange': 'Dim Reflections Range',
    }),
    'lashes': (LASHES, {
        'melanin': 'HairMelanin',
        'redness': 'HairRedness',
        'roughness': 'Roughness',
        'specular': 'Specular',
    }),
    'bodyMicroDetail': (BODY, {
        'tiling': 'Micro Skin Tiling',
        'normalStrength': 'Micro Skin Normal Strength',
        # Unreal's own spelling.
        'roughness': 'Micro Skin Roughess',
        'cavitySpecular': 'Micro Skin Cavity Specular Multiply',
    }),
}

# The groom components whose hair colour the sidecar records, by its section.
GROOMS = {'hair': 'Hair', 'brows': 'Eyebrows'}
GROOM_VALUES = {'melanin': 'hairMelanin', 'redness': 'hairRedness'}

# Each map's key in the sidecar, its file's name, its slot and the texture parameter it is set by.
PARAMETER_MAPS = (
    ('headScatter', 'Head_Scatter', HEAD, 'Scatter Baked'),
    ('bodyScatter', 'Body_Scatter', BODY, 'Scatter Baked'),
    ('headBentNormalOcclusion', 'Head_BentNormal_AO', HEAD, 'Bent Normal'),
    ('microNormal', 'Skin_Micro_Normal', BODY, 'Micro Skin Details Normal'),
    ('microCavity', 'Skin_Micro_Cavity', BODY, 'Micro Skin Details Cavity'),
    ('bodyMicroMask', 'Body_Micro_Mask', BODY, 'Micro Skin Details Mask'),
    ('irisColor', 'Iris_Color', LEFT_EYE, 'Iris Basecolor Baked'),
    ('irisNormal', 'Iris_Normal', LEFT_EYE, 'Iris Normal Baked'),
    ('leftScleraColor', 'ScleraL_Color', LEFT_EYE, 'Sclera Basecolor Baked'),
    ('rightScleraColor', 'ScleraR_Color', RIGHT_EYE, 'Sclera Basecolor Baked'),
    ('scleraNormal', 'Sclera_Normal', LEFT_EYE, 'Sclera Normal Baked'),
    ('teethSrm', 'Teeth_SRM', TEETH, 'SRM Baked'),
)
# The maps no parameter sets, by the name of the texture in the base material's graph.
GRAPH_MAPS = (
    ('eyeNormal', 'Eye_Normal', LEFT_EYE, 'T_Eye_N'),
    ('eyeMidPlane', 'Eye_MidPlane', LEFT_EYE, 'T_EyeMidPlaneDisplacement'),
    ('tearNormal', 'Tear_Normal', TEAR_LINE, 'T_lacrimal_N'),
)
# The map whose values are floats past 1, which a PNG holds at 16 bits divided by this; its alpha is as it is.
FLOAT_MAP = 'eyeMidPlane'
FLOAT_MAP_SCALE = 2.0

# A virtual texture's parameter is the plain one's with this after it; a material's switch picks between.
VIRTUAL_TEXTURE_SWITCH = 'Use Virtual Texture'
VIRTUAL_TEXTURE_SUFFIX = ' VT'
# Where MetaHuman keeps the flat textures that stand in for a map a material does not have.
PLACEHOLDERS = '/Placeholders/'

GROOM_SETTINGS = ('hair_groups_rendering', 'hair_groups_interpolation', 'hair_groups_lod')

# How far apart, relatively, a value in the sidecar and Unreal's may be and still be the same: Unreal's are
# 32-bit floats, and one typed by hand has fewer digits.
SAME = 1e-5

NEW_SIDECAR = '''# What Unreal keeps in .uasset files and its MetaHuman export leaves out, written by Jettison's
# source/tools/unreal/export-materials.py; the format is in its docs/characters.md, "Unreal's values
# beside an export".
version: 1
'''


def path_of(thing):
    return thing.get_path_name() if thing else None


def number(value):
    """A 32-bit float without the digits its width does not hold."""
    return float(f'{value:.6g}')


def colour(value):
    return [number(value.r), number(value.g), number(value.b)]


def read_material(material):
    """A material's parameters, by kind and name, with its profile and the textures in its graph."""
    library = unreal.MaterialEditingLibrary
    base = material.get_base_material()
    profile = base.get_editor_property('subsurface_profile')
    # A base material has no override of its own.
    if optional_property(material, 'override_subsurface_profile'):
        profile = material.get_editor_property('subsurface_profile')
    record = {'base': base, 'profile': profile, 'scalars': {}, 'vectors': {}, 'textures': {}, 'switches': {},
              'graph': list(library.get_material_used_textures(base))}
    if isinstance(material, unreal.MaterialInstanceConstant):
        for name in library.get_scalar_parameter_names(material):
            record['scalars'][str(name)] = number(
                library.get_material_instance_scalar_parameter_value(material, name))
        for name in library.get_vector_parameter_names(material):
            value = library.get_material_instance_vector_parameter_value(material, name)
            record['vectors'][str(name)] = colour(value) + [number(value.a)]
        for name in library.get_texture_parameter_names(material):
            record['textures'][str(name)] = library.get_material_instance_texture_parameter_value(
                material, name)
        for name in library.get_static_switch_parameter_names(material):
            record['switches'][str(name)] = library.get_material_instance_static_switch_parameter_value(
                material, name)
    return record


def components(blueprint):
    """The Blueprint's mesh and groom components by name, each with its asset and materials by slot."""
    subsystem = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    library = unreal.SubobjectDataBlueprintFunctionLibrary
    found = {}
    for handle in subsystem.k2_gather_subobject_data_for_blueprint(blueprint) or []:
        data = subsystem.k2_find_subobject_data_from_handle(handle)
        component = library.get_associated_object(data)
        if isinstance(component, unreal.SkeletalMeshComponent):
            asset, slots = component.get_editor_property('skeletal_mesh_asset'), 'materials'
            slot_name, slot_material = 'material_slot_name', 'material_interface'
        elif isinstance(component, unreal.GroomComponent):
            asset, slots = component.get_editor_property('groom_asset'), 'hair_groups_materials'
            slot_name, slot_material = 'slot_name', 'material'
        else:
            continue
        if asset is None:
            continue
        overrides = list(component.get_editor_property('override_materials') or [])
        materials = {}
        for index, slot in enumerate(asset.get_editor_property(slots) or []):
            override = overrides[index] if index < len(overrides) else None
            name = str(slot.get_editor_property(slot_name))
            materials[name] = override or slot.get_editor_property(slot_material)
        found[str(library.get_variable_name(data))] = {'asset': asset, 'materials': materials}
    return found


def profile_values(profile):
    settings = profile.get_editor_property('settings')
    values = {'asset': path_of(profile)}
    values.update({key: colour(settings.get_editor_property(name)) for key, name in PROFILE_COLOURS.items()})
    distance = settings.get_editor_property('mean_free_path_distance')
    values['meanFreePathDistance'] = number(distance / CENTIMETRES_PER_METRE)
    values.update({key: number(settings.get_editor_property(name)) for key, name in PROFILE_NUMBERS.items()})
    return values


def read_exr(filename):
    """The red and alpha of an EXR as Unreal writes it, RGBA half floats in ZIP blocks of 16 lines: its
    width, and a pair of rows for each line. Unreal exports a float texture as nothing else, and its Python
    has no image library."""
    with open(filename, 'rb') as file:
        data = file.read()
    attributes, at = {}, 8
    while data[at]:
        name_end = data.index(b'\0', at)
        type_end = data.index(b'\0', name_end + 1)
        size = struct.unpack_from('<I', data, type_end + 1)[0]
        attributes[data[at:name_end]] = data[type_end + 5:type_end + 5 + size]
        at = type_end + 5 + size
    half, zip_16 = 1, 3
    channels = [struct.unpack_from('<I', attributes[b'channels'], 18 * i + 2)[0] for i in range(4)]
    if (attributes[b'channels'][0::18] != b'ABGR\0' or channels != [half] * 4
            or attributes[b'compression'][0] != zip_16):
        raise ValueError(f'{filename} is not RGBA half floats in ZIP blocks')
    left, top, right, bottom = struct.unpack('<4i', attributes[b'dataWindow'])
    width, height = right - left + 1, bottom - top + 1
    rows = []
    for offset in struct.unpack_from(f'<{(height + 15) // 16}Q', data, at + 1):
        line, size = struct.unpack_from('<2i', data, offset)
        lines = min(16, bottom - line + 1)
        block = data[offset + 8:offset + 8 + size]
        # A block that ZIP would not shrink is stored as it is.
        if size < lines * width * 8:
            packed = zlib.decompress(block)
            # Each byte is the step from the last, and the even bytes come before the odd.
            steps = bytes(itertools.accumulate(packed, lambda last, step: (last + step - 128) & 255))
            middle = (len(steps) + 1) // 2
            whole = bytearray(len(steps))
            whole[0::2], whole[1::2] = steps[:middle], steps[middle:]
            block = bytes(whole)
        for index in range(lines):
            alpha, _, _, red = (struct.unpack_from(f'<{width}e', block, (index * 4 + channel) * width * 2)
                                for channel in range(4))
            rows.append((red, alpha))
    return width, rows


def write_png(filename, width, rows):
    """A 16-bit PNG of grey and alpha, the grey over FLOAT_MAP_SCALE."""
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))

    def level(value):
        if not 0.0 <= value <= 1.0:
            raise ValueError(f'{filename} would clip a value: raise FLOAT_MAP_SCALE')
        return round(value * 65535)

    lines = bytearray()
    for red, alpha in rows:
        pixels = [level(value) for pair in zip((value / FLOAT_MAP_SCALE for value in red), alpha)
                  for value in pair]
        lines += b'\0' + struct.pack(f'>{2 * width}H', *pixels)
    grey_and_alpha = 4
    with open(filename, 'wb') as file:
        file.write(b'\x89PNG\r\n\x1a\n'
                   + chunk(b'IHDR', struct.pack('>2I5B', width, len(rows), 16, grey_and_alpha, 0, 0, 0))
                   + chunk(b'IDAT', zlib.compress(bytes(lines), 9)) + chunk(b'IEND', b''))


def export_texture(texture, filename):
    if not export(texture, filename):
        raise RuntimeError(f'{path_of(texture)} did not export to {filename}')


def export_maps(records, folder):
    """Writes the maps, and gives the sidecar's maps section: each one's path in the character's folder."""
    def parameter_texture(record, parameter):
        virtual = parameter + VIRTUAL_TEXTURE_SUFFIX
        if record['switches'].get(VIRTUAL_TEXTURE_SWITCH) and virtual in record['textures']:
            return record['textures'][virtual]
        return record['textures'].get(parameter)

    def graph_texture(record, wanted):
        return next((texture for texture in record['graph'] if texture and texture.get_name() == wanted), None)

    chosen = [(key, name, parameter_texture(records[slot], parameter))
              for key, name, slot, parameter in PARAMETER_MAPS]
    chosen += [(key, name, graph_texture(records[slot], wanted)) for key, name, slot, wanted in GRAPH_MAPS]
    os.makedirs(os.path.join(folder, 'Unreal', 'Maps'), exist_ok=True)
    maps = {}
    for key, name, texture in chosen:
        if texture is None or PLACEHOLDERS in path_of(texture):
            unreal.log_warning(f'export_materials: the character has no {key} map')
            maps[key] = None
            continue
        maps[key] = f'Unreal/Maps/{name}.png'
        filename = os.path.join(folder, maps[key])
        if key == FLOAT_MAP:
            with tempfile.TemporaryDirectory() as work:
                exr = os.path.join(work, f'{name}.exr')
                export_texture(texture, exr)
                write_png(filename, *read_exr(exr))
        else:
            export_texture(texture, filename)
    maps[f'{FLOAT_MAP}Scale'] = FLOAT_MAP_SCALE
    return maps


def warn_of_different_eyes(left, right):
    """The sidecar has one iris, the left's."""
    different = [name for kind in ('scalars', 'vectors') for name, value in left[kind].items()
                 if (name.startswith(('Iris', 'Pupil')) or name in SECTIONS['eyes'][1].values())
                 and right[kind].get(name) != value]
    if different:
        unreal.log_warning('export_materials: the eyes differ, and the left is the one exported: '
                           + ', '.join(different))


def yaml_text(value):
    if value is None:
        return '~'
    if isinstance(value, list):
        return '[' + ', '.join(str(item) for item in value) + ']'
    return str(value)


def is_same(text, value):
    """Whether a value's text in the sidecar is the value, to the digits typed."""
    if value is None or isinstance(value, str):
        return text == yaml_text(value)
    values = value if isinstance(value, list) else [value]
    try:
        given = [float(item) for item in text.strip('[]').split(',')]
    except ValueError:
        return False
    return len(given) == len(values) and all(
        math.isclose(a, b, rel_tol=SAME) for a, b in zip(given, values))


def set_values(lines, section, values):
    """Sets a section's values among the sidecar's lines, where they are or else at the section's end;
    returns what changed."""
    if f'{section}:' not in lines:
        lines += ['', f'{section}:']
    start = lines.index(f'{section}:') + 1
    changed = []
    for key, value in values.items():
        end = start
        while end < len(lines) and lines[end].startswith(' '):
            end += 1
        for index in range(start, end):
            match = re.match(rf'  {re.escape(key)}:\s*(.*?)(\s+#.*)?$', lines[index])
            if match:
                if not is_same(match[1], value):
                    lines[index] = f'  {key}: {yaml_text(value)}{match[2] or ""}'
                    changed.append(f'{section}.{key}: {match[1]} is now {yaml_text(value)}')
                break
        else:
            lines.insert(end, f'  {key}: {yaml_text(value)}')
            changed.append(f'{section}.{key}: {yaml_text(value)}, new')
    return changed


def write_sidecar(filename, sections):
    text = NEW_SIDECAR
    if os.path.exists(filename):
        with open(filename, encoding='utf-8') as file:
            text = file.read()
    lines = text.rstrip('\n').split('\n')
    changed = [change for section, values in sections.items()
               for change in set_values(lines, section, values)]
    if changed:
        with open(filename, 'w', encoding='utf-8', newline='\n') as file:
            file.write('\n'.join(lines) + '\n')
    return changed


def write_materials(filename, name, parts, profiles):
    """Every parameter of every material the character uses, for what the sidecar does not take."""
    materials, textures = {}, {}
    for part in parts.values():
        for material in part['materials'].values():
            if material is None or path_of(material) in materials:
                continue
            record = read_material(material)
            for texture in list(record['textures'].values()) + record['graph']:
                if texture:
                    textures[path_of(texture)] = {
                        'srgb': texture.get_editor_property('srgb'),
                        'compression': texture.get_editor_property('compression_settings').name,
                    }
            materials[path_of(material)] = {
                'parent': path_of(optional_property(material, 'parent')),
                'base': path_of(record['base']),
                'blend': record['base'].get_editor_property('blend_mode').name,
                'shading': record['base'].get_editor_property('shading_model').name,
                'profile': path_of(record['profile']),
                'scalars': record['scalars'],
                'vectors': record['vectors'],
                'switches': record['switches'],
                'textures': {key: path_of(texture) for key, texture in record['textures'].items()},
                'graphTextures': [path_of(texture) for texture in record['graph']],
            }
    described = {}
    for key, part in parts.items():
        described[key] = {'asset': path_of(part['asset']),
                          'materials': {slot: path_of(material) for slot, material in part['materials'].items()}}
        if isinstance(part['asset'], unreal.GroomAsset):
            for setting in GROOM_SETTINGS:
                described[key][setting] = [group.export_text()
                                           for group in part['asset'].get_editor_property(setting) or []]
    with open(filename, 'w', encoding='utf-8', newline='\n') as file:
        json.dump({
            'metaHumanName': name,
            'engine': unreal.SystemLibrary.get_engine_version(),
            'components': described,
            'profiles': profiles,
            'materials': materials,
            'textures': textures,
        }, file, indent=1, sort_keys=True)
        file.write('\n')


def main(argv):
    if len(argv) not in (1, 2):
        unreal.log_error('usage: export-materials.py <character> [characters root]')
        return
    name = argv[0]
    folder = os.path.normpath(os.path.join(argv[1] if len(argv) == 2 else DEFAULT_ROOT, name))
    blueprint = unreal.load_asset(f'/Game/MetaHumans/{name}/BP_{name}')
    if blueprint is None:
        unreal.log_error(f'export_materials: no /Game/MetaHumans/{name}/BP_{name}')
        return

    parts = components(blueprint)
    materials = {slot: material for part in parts.values() if isinstance(part['asset'], unreal.SkeletalMesh)
                 for slot, material in part['materials'].items()}
    wanted = (BODY, HEAD, LEFT_EYE, RIGHT_EYE, EYE_OCCLUSION, TEAR_LINE, TEETH, LASHES)
    missing = [slot for slot in wanted if materials.get(slot) is None]
    if missing:
        unreal.log_error(f'export_materials: {name} has no material in ' + ', '.join(missing))
        return
    records = {slot: read_material(materials[slot]) for slot in wanted}

    profiles = {section: profile_values(records[slot]['profile']) for section, slot in PROFILES.items()}
    sections = dict(profiles)
    for section, component in GROOMS.items():
        if component in parts:
            scalars = read_material(next(iter(parts[component]['materials'].values())))['scalars']
            sections[section] = {key: scalars[parameter] for key, parameter in GROOM_VALUES.items()}
    for section, (slot, keys) in SECTIONS.items():
        record = records[slot]
        sections[section] = {key: record['scalars'][parameter] if parameter in record['scalars']
                             else record['vectors'][parameter][:3] for key, parameter in keys.items()}
    warn_of_different_eyes(records[LEFT_EYE], records[RIGHT_EYE])

    sections['maps'] = export_maps(records, folder)
    write_materials(os.path.join(folder, 'Unreal', 'materials.json'), name, parts, profiles)
    changed = write_sidecar(os.path.join(folder, f'{name}.unreal.yaml'), sections)
    for change in changed:
        unreal.log(f'export_materials: {change}')
    exported = sum(1 for key, *_ in PARAMETER_MAPS + GRAPH_MAPS if sections['maps'][key])
    unreal.log(f'export_materials: {exported} maps and {len(changed)} changed values written to {folder}')


if __name__ == '__main__':
    main(sys.argv[1:])
