# Exports a MetaHuman's grooms as cards, for J59b's card hair (docs/characters.md, "J59b. A
# MetaHuman's card hair"): each Groom asset under the character's content folder or used by a Blueprint
# there, wherever it lives (MetaHuman's brows and lashes can be shared assets outside it), its card
# and helmet meshes and their textures, and its materials' parameters, which hold the hair's colour
# (its melanin), as no texture does. Written for Unreal Engine 5.8, with the glTF Exporter plugin enabled. Run it in
# Unreal's Output Log with the console set to Cmd:
#
#   py "G:/projects/metahuman/export-grooms.py" betty
#   py "G:/projects/metahuman/export-grooms.py" betty "G:/projects/characters"
#
# (With the console set to Python instead, leave out the leading py.)
#
# The first argument is the character: its name (looked for in /Game/MetaHumans/<name>), or its folder
# as a Content Browser path (/Game/MetaHumans/betty), a project-relative path (Content/MetaHumans/betty)
# or a disk path (G:/projects/metahuman/Content/MetaHumans/betty). The second is the root of the
# characters project, G:/projects/characters by default; the export goes to <root>/<name>/Grooms:
#
#   <name>/Grooms/<groom>/<asset>.glb and .tga (or .png), and <name>/Grooms/GroomManifest.json
#
# The manifest gives each card and helmet group's group and level, whether the groom asset references
# it (MetaHuman assembles levels beside the groom that it does not use; they are exported too, with
# referenced false, their group and level read from their names), its mesh, its textures by their
# place in the group's texture list with the group's texture layout (Unreal's reference does not say
# what each place holds; the assets' names do), each material slot's parameters (MetaHuman's shared
# defaults), and, as characterMaterials, the parameters of the character's own MI_WI_<groom>_* instances
# beside the groom or in the character's folder, and, as components, the groom components of the
# character's Blueprints that use it, each with its materials (an override where the component sets one,
# by slot index) and their parameters, which hold its actual hair colour. Paths in it are
# relative to the Grooms folder. Meshes are exported in the groom's own space; its binding to the head
# is not applied. A groom with no cards is noted: generate them in its editor if it needs them.
import json
import os
import re
import sys

import unreal

DEFAULT_ROOT = 'G:/projects/characters'
METAHUMANS = '/Game/MetaHumans'
GROOM_CLASS = unreal.TopLevelAssetPath('/Script/HairStrandsCore', 'GroomAsset')
STATIC_MESH_CLASS = unreal.TopLevelAssetPath('/Script/Engine', 'StaticMesh')
MATERIAL_INSTANCE_CLASS =unreal.TopLevelAssetPath('/Script/Engine', 'MaterialInstanceConstant')
BLUEPRINT_CLASS = unreal.TopLevelAssetPath('/Script/Engine', 'Blueprint')
GROOM = 'GroomAsset'

# How many references deep a groom is looked for from the character's Blueprints: a component's groom is
# one, a groom reached through a groom binding or a data asset two.
GROOM_REFERENCE_DEPTH = 2

# Packages that hold no groom, not followed.
NO_GROOMS = ('/Script/', '/Engine/')

# A parameter that says the material colours the hair by melanin, as MetaHuman's hair materials do.
MELANIN = 'melanin'

# Texture formats to try, in order: TGA cannot hold every source format (16-bit or float sources).
TEXTURE_EXTENSIONS = ('.tga', '.png', '.exr')


def content_path(argument):
    """The character's folder as Unreal's asset registry names it, /Game/..., from any usual spelling."""
    path = argument.strip().strip('"').replace('\\', '/').rstrip('/')
    if path.startswith('/Game'):
        return path
    content = os.path.abspath(unreal.Paths.convert_relative_path_to_full(
        unreal.Paths.project_content_dir())).replace('\\', '/').rstrip('/')
    if os.path.isabs(path):
        absolute = os.path.abspath(path).replace('\\', '/')
        if absolute.lower().startswith(content.lower() + '/'):
            return '/Game/' + absolute[len(content) + 1:]
        unreal.log_error(f'export_grooms: {argument} is not inside the project content folder {content}')
        return None
    if path.lower().startswith('content/'):
        return '/Game/' + path[len('content/'):]
    if '/' not in path:
        return f'{METAHUMANS}/{path}'
    return '/Game/' + path


def character_name(folder):
    """The character's name: the folder under /Game/MetaHumans, or else the last part of the path."""
    parts = folder.split('/')
    lowered = [part.lower() for part in parts]
    if 'metahumans' in lowered:
        index = lowered.index('metahumans')
        if index + 1 < len(parts):
            return parts[index + 1]
    return parts[-1]


def export(asset, filename, exporter=None):
    """Exports an asset; with no exporter, Unreal picks one by the filename's extension."""
    task = unreal.AssetExportTask()
    task.object = asset
    task.filename = filename
    if exporter is not None:
        task.exporter = exporter
    task.automated = True
    task.prompt = False
    task.replace_identical = True
    return bool(unreal.Exporter.run_asset_export_task(task))


def prop(struct, name, default=None):
    try:
        return struct.get_editor_property(name)
    except Exception:
        return default


def enum_name(value):
    """An Unreal enum value's name, LAYOUT2, rather than its repr."""
    return getattr(value, 'name', None) or str(value) if value is not None else None


def parameters(material):
    """A material instance's scalar and vector parameters, by name; nothing for a base material."""
    if not isinstance(material, unreal.MaterialInstanceConstant):
        return {}, {}
    library = unreal.MaterialEditingLibrary
    scalars = {str(name): library.get_material_instance_scalar_parameter_value(material, name)
               for name in library.get_scalar_parameter_names(material)}
    vectors = {}
    for name in library.get_vector_parameter_names(material):
        colour = library.get_material_instance_vector_parameter_value(material, name)
        vectors[str(name)] = [colour.r, colour.g, colour.b, colour.a]
    return scalars, vectors


def dependencies(registry, package):
    """The packages a package references, hard or soft."""
    options = unreal.AssetRegistryDependencyOptions(
        include_soft_package_references=True, include_hard_package_references=True,
        include_searchable_names=False, include_soft_management_references=False,
        include_hard_management_references=False)
    return [str(name) for name in registry.get_dependencies(package, options) or []
            if not str(name).startswith(NO_GROOMS)]


def asset_classes(registry, package):
    return {str(data.asset_class_path.asset_name)
            for data in registry.get_assets_by_package_name(package) or []}


def used_grooms(registry, folder):
    """The packages of the grooms the character's Blueprints use, wherever they live."""
    frontier = {str(data.package_name) for data in registry.get_assets(unreal.ARFilter(
        package_paths=[folder], recursive_paths=True, class_paths=[BLUEPRINT_CLASS])) or []}
    if not frontier:
        unreal.log_warning(f'export_grooms: no Blueprint under {folder}; '
                           'only the grooms in it are exported')
    seen, grooms = set(frontier), set()
    for _ in range(GROOM_REFERENCE_DEPTH):
        following = set()
        for package in frontier:
            for dependency in dependencies(registry, package):
                if dependency in seen:
                    continue
                seen.add(dependency)
                if GROOM in asset_classes(registry, dependency):
                    grooms.add(dependency)
                else:
                    following.add(dependency)
        frontier = following
    return grooms


def groom_components(registry, folder):
    """The groom components of the character's Blueprints, by their groom's path: each with its
    Blueprint, its name and its materials, an override where the component sets one (by slot index, the
    groom's hair_groups_materials order) and the groom's own material where it does not."""
    subsystem = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    library = unreal.SubobjectDataBlueprintFunctionLibrary
    found, seen = {}, set()
    for data in registry.get_assets(unreal.ARFilter(
            package_paths=[folder], recursive_paths=True, class_paths=[BLUEPRINT_CLASS])) or []:
        blueprint = data.get_asset()
        if blueprint is None:
            continue
        try:
            handles = subsystem.k2_gather_subobject_data_for_blueprint(blueprint) or []
        except Exception as error:
            unreal.log_warning(f'export_grooms: could not read the components of '
                               f'{blueprint.get_path_name()}: {error}')
            continue
        for handle in handles:
            try:
                subobject = subsystem.k2_find_subobject_data_from_handle(handle)
                # get_object is deprecated for get_associated_object, which a Blueprint's components
                # answer with their template, as wanted here.
                if hasattr(library, 'get_associated_object'):
                    component = library.get_associated_object(subobject)
                else:
                    component = library.get_object(subobject)
                variable = str(library.get_variable_name(subobject))
            except Exception:
                continue
            if not isinstance(component, unreal.GroomComponent):
                continue
            # The subsystem can hand back one component under more than one handle.
            key = (blueprint.get_path_name(), variable)
            if key in seen:
                continue
            seen.add(key)
            groom = prop(component, 'groom_asset')
            if groom is None:
                continue
            overrides = list(prop(component, 'override_materials') or [])
            slots = prop(groom, 'hair_groups_materials') or []
            materials = []
            for index in range(max(len(overrides), len(slots))):
                override = overrides[index] if index < len(overrides) else None
                material = override or (prop(slots[index], 'material') if index < len(slots) else None)
                scalars, vectors = parameters(material)
                parent = prop(material, 'parent') if material is not None else None
                materials.append({
                    'slot': str(prop(slots[index], 'slot_name', '')) if index < len(slots) else None,
                    'overridden': override is not None,
                    'material': material.get_path_name() if material else None,
                    'parent': parent.get_path_name() if parent else None,
                    'scalars': scalars,
                    'vectors': vectors,
                })
            melanin = {name: value for entry in materials for name, value in entry['scalars'].items()
                       if name.lower() in ('hairmelanin', 'hairredness')}
            unreal.log(f'export_grooms: {blueprint.get_name()}.{variable} uses {groom.get_name()}, '
                       f'{sum(entry["overridden"] for entry in materials)} of {len(materials)} materials '
                       f'overridden; {melanin}')
            found.setdefault(groom.get_path_name(), []).append({
                'blueprint': blueprint.get_path_name(),
                'component': variable,
                'materials': materials,
            })
    return found


def export_groom(groom, out, folder, components):
    name = groom.get_name()
    os.makedirs(os.path.join(out, name), exist_ok=True)
    written = {}

    def mesh_file(mesh):
        # A mesh two groups share is written once.
        key = mesh.get_path_name()
        if key not in written:
            relative = f'{name}/{mesh.get_name()}.glb'
            ok = export(mesh, os.path.join(out, relative), unreal.GLTFStaticMeshExporter())
            if not ok:
                unreal.log_error(f'export_grooms: {key} did not export to glTF')
            written[key] = relative if ok else None
        return written[key]

    def texture_file(texture):
        key = texture.get_path_name()
        if key not in written:
            written[key] = None
            for extension in TEXTURE_EXTENSIONS:
                relative = f'{name}/{texture.get_name()}{extension}'
                if export(texture, os.path.join(out, relative)):
                    written[key] = relative
                    break
            else:
                unreal.log_error(f'export_grooms: {key} did not export as any of {TEXTURE_EXTENSIONS}')
        return written[key]

    def groups(descriptions, kind):
        records = []
        for description in descriptions or []:
            mesh = prop(description, 'imported_mesh')
            if mesh is None and kind == 'cards':
                mesh = prop(description, 'procedural_mesh')
            if mesh is None:
                continue
            textures = prop(description, 'textures')
            records.append({
                'referenced': True,
                'group': prop(description, 'group_index'),
                'level': prop(description, 'lod_index'),
                'materialSlot': str(prop(description, 'material_slot_name', '')),
                'mesh': mesh_file(mesh),
                'layout': enum_name(prop(textures, 'layout')) if textures else None,
                'textures': [texture_file(texture) if texture else None
                             for texture in (prop(textures, 'textures') or [])] if textures else [],
            })
        return records

    cards = groups(prop(groom, 'hair_groups_cards'), 'cards')
    helmets = groups(prop(groom, 'hair_groups_meshes'), 'meshes')

    # MetaHuman assembles more card and helmet levels beside the groom than the groom itself uses
    # (<groom>_CardsMesh_Group<g>_LOD<l>, <groom>_Helmet_LOD<l>). Export those too, marked unreferenced;
    # their group and level come from their names, and their textures are taken from a referenced
    # entry of the same kind and group, as the levels share one atlas.
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    package = groom.get_path_name().rsplit('/', 1)[0]
    # Hair names them _CardsMesh_, brows _CardMesh_.
    card_name = re.compile(re.escape(name) + r'_Cards?Mesh_Group(\d+)_LOD(\d+)$', re.IGNORECASE)
    helmet_name = re.compile(re.escape(name) + r'_Helmet(?:_Group(\d+))?_LOD(\d+)$', re.IGNORECASE)
    for data in registry.get_assets(unreal.ARFilter(
            package_paths=[package], class_paths=[STATIC_MESH_CLASS])) or []:
        asset_name = str(data.asset_name)
        for pattern, records in ((card_name, cards), (helmet_name, helmets)):
            match = pattern.match(asset_name)
            if not match:
                continue
            mesh = data.get_asset()
            if mesh is None or mesh.get_path_name() in written:
                break
            group, level = int(match.group(1) or 0), int(match.group(2))
            sibling = next((record for record in records
                            if record['referenced'] and record['group'] == group), None)
            records.append({
                'referenced': False,
                'group': group,
                'level': level,
                'materialSlot': sibling['materialSlot'] if sibling else '',
                'mesh': mesh_file(mesh),
                'layout': sibling['layout'] if sibling else None,
                'textures': list(sibling['textures']) if sibling else [],
            })
            break
    for records in (cards, helmets):
        records.sort(key=lambda record: (record['group'], record['level']))

    materials = []
    for slot in prop(groom, 'hair_groups_materials') or []:
        material = prop(slot, 'material')
        scalars, vectors = parameters(material)
        materials.append({
            'slot': str(prop(slot, 'slot_name', '')),
            'material': material.get_path_name() if material else None,
            'scalars': scalars,
            'vectors': vectors,
        })
    # The groom's own slots hold MetaHuman's shared defaults; the character's colour is in the instances
    # assembled beside the groom (MI_WI_<groom>_Hair, _Hair_Cards, _Hair_Helmet), which its Blueprint's
    # groom components use. Read those too.
    # A shared groom's instances are in the character's folder, not beside it.
    character = []
    beside = registry.get_assets(unreal.ARFilter(
        package_paths=[package], class_paths=[MATERIAL_INSTANCE_CLASS])) or []
    in_folder = registry.get_assets(unreal.ARFilter(
        package_paths=[folder], recursive_paths=True, class_paths=[MATERIAL_INSTANCE_CLASS])) or []
    instances = list(beside) + list(in_folder)
    for data in {(str(data.package_name), str(data.asset_name)): data for data in instances}.values():
        if name.lower() not in str(data.asset_name).lower():
            continue
        material = data.get_asset()
        scalars, vectors = parameters(material)
        parent = material.get_editor_property('parent')
        character.append({
            'material': material.get_path_name(),
            'parent': parent.get_path_name() if parent else None,
            'scalars': scalars,
            'vectors': vectors,
        })
    return {'asset': groom.get_path_name(), 'cards': cards, 'helmets': helmets, 'materials': materials,
            'characterMaterials': character,
            'components': components.get(groom.get_path_name(), [])}


def main(argv):
    if len(argv) not in (2, 3):
        unreal.log_error('usage: export-grooms.py <character name or folder> [characters root]')
        return 2
    if not hasattr(unreal, 'GLTFStaticMeshExporter'):
        unreal.log_error('export_grooms: enable the glTF Exporter plugin and restart the editor')
        return 2

    folder = content_path(argv[1])
    if folder is None:
        return 2
    name = character_name(folder)
    root = os.path.expanduser(argv[2]) if len(argv) == 3 else DEFAULT_ROOT
    out = os.path.normpath(os.path.join(root, name, 'Grooms'))

    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.scan_paths_synchronous([folder], True)
    found = list(registry.get_assets(unreal.ARFilter(
        package_paths=[folder], recursive_paths=True, class_paths=[GROOM_CLASS])) or [])
    found += [data for package in used_grooms(registry, folder)
              for data in registry.get_assets_by_package_name(package) or []
              if str(data.asset_class_path.asset_name) == GROOM]
    grooms = list({groom.get_path_name(): groom for groom in (data.get_asset() for data in found)
                   if groom is not None}.values())
    if not grooms:
        unreal.log_error(f'export_grooms: no Groom asset under {folder} (from {argv[1]})')
        return 1
    unreal.log(f'export_grooms: {len(grooms)} grooms in or used from {folder}: '
               + ', '.join(groom.get_path_name() for groom in grooms))

    os.makedirs(out, exist_ok=True)
    components = groom_components(registry, folder)
    records = [export_groom(groom, out, folder, components) for groom in grooms]
    with open(os.path.join(out, 'GroomManifest.json'), 'w') as file:
        json.dump({
            'metaHumanName': name,
            'folder': folder,
            'engine': unreal.SystemLibrary.get_engine_version(),
            'grooms': records,
        }, file, indent=1)

    cards = sum(len(record['cards']) for record in records)
    helmets = sum(len(record['helmets']) for record in records)
    unreal.log(f'export_grooms: {len(records)} grooms, {cards} card groups, {helmets} helmet groups; '
               f'written to {out}')
    for record in records:
        if not record['cards']:
            unreal.log(f'export_grooms: {record["asset"]} has no cards (strands only); generate them in '
                       'its editor if the game needs it')
    if not any(MELANIN in parameter.lower() for record in records
               for material in record['materials'] + record['characterMaterials']
               + [entry for component in record['components'] for entry in component['materials']]
               for parameter in material['scalars']):
        unreal.log_warning('export_grooms: no material read has a melanin parameter; type the hair '
                           f'colour into {name}.unreal.yaml by hand')
    return 0 if cards else 1


if __name__ == '__main__':
    # Unreal's py command does not exit; the status is logged above.
    main(sys.argv)
