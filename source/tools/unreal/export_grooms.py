# Exports a MetaHuman's grooms as cards, for J59b's card hair (docs/characters.md, "J59b. A
# MetaHuman's card hair"): each Groom asset under a content folder, its card meshes and their textures,
# and its materials' parameters, which hold the hair's colour (its melanin), as no texture does. Written
# for Unreal Engine 5.8, with the glTF Exporter plugin enabled. Run it in Unreal's Output Log with the
# console set to Python:
#
#   py "<checkout>/source/tools/unreal/export_grooms.py" /Game/MetaHumans/<Name> <out directory>
#
# It writes <out>/<groom>/<asset>.glb and .tga and <out>/GroomManifest.json: each card group's group
# and level, its mesh, its textures by their place in the group's texture list with the group's
# texture layout (Unreal's reference does not say what each place holds; the assets' names do), and
# each material slot's parameters. Meshes are exported in the groom's own space; its binding to the
# head is not applied. A groom with no cards is warned of: generate them in its editor first. Its
# Unreal calls are checked against 5.8's Python reference, not yet run.
import json
import os
import sys

import unreal

GROOM_CLASS = 'GroomAsset'

# A parameter that says the material colours the hair by melanin, as MetaHuman's hair materials do.
MELANIN = 'melanin'


def export(asset, filename, exporter):
    task = unreal.AssetExportTask()
    task.object = asset
    task.filename = filename
    task.exporter = exporter
    task.automated = True
    task.prompt = False
    task.replace_identical = True
    if not unreal.Exporter.run_asset_export_task(task):
        unreal.log_error(f'export_grooms: {asset.get_path_name()} did not export to {filename}')
        return False
    return True


def parameters(material):
    """A material instance's scalar and vector parameters, by name; nothing for a base material."""
    if not isinstance(material, unreal.MaterialInstance):
        return {}, {}
    library = unreal.MaterialEditingLibrary
    scalars = {str(name): library.get_material_instance_scalar_parameter_value(material, name)
               for name in library.get_scalar_parameter_names(material)}
    vectors = {}
    for name in library.get_vector_parameter_names(material):
        colour = library.get_material_instance_vector_parameter_value(material, name)
        vectors[str(name)] = [colour.r, colour.g, colour.b, colour.a]
    return scalars, vectors


def export_groom(groom, out):
    name = groom.get_name()
    os.makedirs(os.path.join(out, name), exist_ok=True)
    exported = set()

    def file_of(asset, extension, exporter):
        # A mesh or texture two groups share is written once.
        relative = os.path.join(name, asset.get_name() + extension)
        if relative not in exported and export(asset, os.path.join(out, relative), exporter):
            exported.add(relative)
        return relative if relative in exported else None

    cards = []
    for description in groom.hair_groups_cards:
        mesh = description.imported_mesh
        if mesh is None:
            continue
        textures = description.textures
        cards.append({
            'group': description.group_index,
            'level': description.lod_index,
            'mesh': file_of(mesh, '.glb', unreal.GLTFStaticMeshExporter()),
            'layout': str(textures.layout),
            'textures': [file_of(texture, '.tga', unreal.TextureExporterTGA()) if texture else None
                         for texture in textures.textures],
        })

    materials = []
    for slot in groom.hair_groups_materials:
        scalars, vectors = parameters(slot.material)
        materials.append({
            'slot': str(slot.slot_name),
            'material': slot.material.get_path_name() if slot.material else None,
            'scalars': scalars,
            'vectors': vectors,
        })
    return {'asset': groom.get_path_name(), 'cards': cards, 'materials': materials}


def main(argv):
    if len(argv) != 3:
        unreal.log_error('usage: export_grooms.py <content folder> <out directory>')
        return 2
    if not hasattr(unreal, 'GLTFStaticMeshExporter'):
        unreal.log_error('export_grooms: enable the glTF Exporter plugin and restart the editor')
        return 2
    root, out = argv[1], os.path.expanduser(argv[2])
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    grooms = [data.get_asset() for data in registry.get_assets_by_path(root, recursive=True) or []
              if str(data.asset_class_path.asset_name) == GROOM_CLASS]
    if not grooms:
        unreal.log_error(f'export_grooms: no Groom asset under {root}')
        return 1

    os.makedirs(out, exist_ok=True)
    records = [export_groom(groom, out) for groom in grooms]
    with open(os.path.join(out, 'GroomManifest.json'), 'w') as file:
        json.dump({
            'root': root,
            'engine': unreal.SystemLibrary.get_engine_version(),
            'grooms': records,
        }, file, indent=1)

    cards = sum(len(record['cards']) for record in records)
    unreal.log(f'export_grooms: {len(records)} grooms, {cards} card groups; written to {out}')
    for record in records:
        if not record['cards']:
            unreal.log_warning(f'export_grooms: {record["asset"]} has no cards; generate them in its '
                               'editor and run this again')
    if not any(MELANIN in parameter.lower() for record in records for material in record['materials']
               for parameter in material['scalars']):
        unreal.log_warning('export_grooms: no material read has a melanin parameter; type the hair '
                           "colour into the export's <name>.unreal.yaml by hand")
    return 0 if cards else 1


if __name__ == '__main__':
    # Unreal's py command does not exit; the status is logged above.
    main(sys.argv)
