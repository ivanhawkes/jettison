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
