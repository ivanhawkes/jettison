# What the Unreal scripts beside it share. Each puts this folder on sys.path before importing it, as
# Unreal runs a script by its path and imports nothing from beside it. Written for Unreal Engine 5.8.
import os

import unreal

# The start of what Unreal 5.8 raises, as a plain Exception, for an editor property a class or struct
# does not have (PythonScriptPlugin's PyWrapperObject.cpp and PyWrapperStruct.cpp,
# FindEditorPropertyImpl).
MISSING_PROPERTY = 'Failed to find property'


def optional_property(thing, name, default=None):
    """An editor property only some of the classes given have, such as a material instance's parent, which
    a base material lacks: the default where this one has none. Anything else Unreal raises is raised, so a
    property that must be there is read with get_editor_property, and a renamed one is an error."""
    try:
        return thing.get_editor_property(name)
    except Exception as error:
        if not str(error).startswith(MISSING_PROPERTY):
            raise
        return default


def export(asset, filename, exporter=None):
    """Exports an asset, saying whether it did; with no exporter, Unreal picks one by the filename's
    extension."""
    task = unreal.AssetExportTask()
    task.object = asset
    task.filename = filename
    if exporter is not None:
        task.exporter = exporter
    task.automated = True
    task.prompt = False
    task.replace_identical = True
    return bool(unreal.Exporter.run_asset_export_task(task))


def game_path(argument):
    """An asset or folder as Unreal's asset registry names it, /Game/..., from a Content Browser path, a
    Copy Reference (/Script/Engine.AnimSequence'/Game/...'), a path from the project (Content/...) or a disk
    path inside the project's Content folder, without an object's name after a dot. Any other path, a bare
    name among them, is given back as it is, for the caller to look up; a disk path outside the project
    gives None."""
    path = argument.strip().strip('"').strip().replace('\\', '/')
    if "'" in path:
        path = path.split("'")[1]
    if not path.startswith('/Game') and os.path.isabs(path):
        content = os.path.abspath(unreal.Paths.convert_relative_path_to_full(
            unreal.Paths.project_content_dir())).replace('\\', '/').rstrip('/')
        absolute = os.path.abspath(path).replace('\\', '/')
        if not absolute.lower().startswith(content.lower() + '/'):
            return None
        path = '/Game/' + absolute[len(content) + 1:]
    elif path.lower().startswith('content/'):
        path = '/Game/' + path[len('content/'):]
    return path.split('.')[0].rstrip('/')


def find_sequence(argument, script):
    """The Animation Sequence an argument names, as its path, its Copy Reference or its name alone, looked
    for under /Game: the asset's path and the asset, or None, the reason logged as the script's; a path
    with nothing there names the sequences of its name."""
    asset = game_path(argument)
    if asset is None:
        unreal.log_error(f'{script}: {argument} is not inside the project content folder')
        return None
    if not unreal.EditorAssetLibrary.does_asset_exist(asset):
        name = asset.rsplit('/', 1)[-1].split('.')[0]
        registry = unreal.AssetRegistryHelpers.get_asset_registry()
        matches = [str(data.package_name) for data in registry.get_assets(unreal.ARFilter(
            class_paths=[unreal.TopLevelAssetPath('/Script/Engine', 'AnimSequence')],
            package_paths=['/Game'], recursive_paths=True)) or []
            if str(data.asset_name).lower() == name.lower()]
        if len(matches) == 1 and '/' not in argument.strip().strip('"\''):
            asset = matches[0]
        else:
            unreal.log_error(f'{script}: no asset at {asset}; Animation Sequences named '
                             f'{name}: {", ".join(matches) or "none"} (the Content Browser\'s '
                             'right-click, Copy Reference, gives the path)')
            return None
    sequence = unreal.EditorAssetLibrary.load_asset(asset)
    if not isinstance(sequence, unreal.AnimSequence):
        unreal.log_error(f'{script}: {asset} is a {type(sequence).__name__}, not an Animation Sequence')
        return None
    return asset, sequence


def float_curves(sequence):
    """Every float curve on an Animation Sequence, by name: its keys' times, in seconds, and values."""
    library = unreal.AnimationLibrary
    curves = {}
    for name in library.get_animation_curve_names(sequence, unreal.RawCurveTrackTypes.RCT_FLOAT):
        times, values = library.get_float_keys(sequence, name)
        curves[str(name)] = (list(times), list(values))
    return curves
