# Brings garments in from files with no window, many at once (docs/clothes.md, "Many at once"): each is put on the one
# wearer, made a garment of as the clothes add-on's Make a Garment does it, and exported with the wearer as a model.
#
#   blender -b --factory-startup --python source/tools/blender/bring_clothes.py -- wearer.glb coat.usd cape.fbx --out models
#
# The wearer is a .blend or a glTF file, its body at rest. What is wrong is said for each, and one the game would refuse
# is not written; the exit code is then 1, and the others are still done.
import argparse
import os
import sys
import traceback

import addon_utils
import bpy

HERE = os.path.dirname(os.path.abspath(__file__))


def start(wearer):
    # Opening a file leaves an add-on that is no part of the preferences behind.
    if wearer.lower().endswith('.blend'):
        bpy.ops.wm.open_mainfile(filepath=wearer)
    else:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=wearer)
    return addon_utils.enable('jettison_clothes', default_set=True)


def bring(path, arguments):
    clothes = start(arguments.wearer)
    thing, given, pattern, said = clothes.bring_in(path)
    own = (given or thing).jettison_garment
    pattern = arguments.pattern or pattern
    thing.jettison_garment.cloth, thing.jettison_garment.reach = arguments.cloth, arguments.reach
    if given is not None and pattern in given.data.uv_layers:
        own.pattern = pattern
    said += clothes.make(thing, given=given, spacing=arguments.spacing, pattern=pattern)
    if arguments.held_above:
        clothes.start_loose(clothes.simulated_of(thing), arguments.held_above)
    wrong = clothes.check()
    for text in said:
        print(f'{path}: {text}')
    for refused, text, _, _ in wrong:
        print(f"{path}: {'REFUSED' if refused else 'warning'}: {text}")
    stem = os.path.join(arguments.out, os.path.splitext(os.path.basename(path))[0])
    if arguments.blend:
        bpy.ops.wm.save_as_mainfile(filepath=f'{os.path.abspath(stem)}.blend')
    if any(refused for refused, *_ in wrong):
        return False
    bpy.ops.export_scene.gltf(filepath=f'{stem}.glb', export_format='GLB', export_animation_mode='ACTIONS')
    print(f'{path}: written to {stem}.glb')
    return True


def main():
    parser = argparse.ArgumentParser(prog='bring_clothes.py', description='Brings garments in from files, each on one wearer')
    parser.add_argument('wearer', help='the .blend, .glb or .gltf file of the body, with its skeleton')
    parser.add_argument('garments', nargs='+', help='USD, FBX, OBJ or Alembic files')
    parser.add_argument('--out', default='.', help='the folder each <garment>.glb is written to')
    parser.add_argument('--cloth', default='wool', help='the name of a cloths/<name>.cloth.yaml')
    parser.add_argument('--reach', type=float, default=0.6, help='how far its loosest may go, in metres')
    parser.add_argument('--held-above', type=float, default=0, help='the height it is held above, in metres')
    parser.add_argument('--spacing', type=float, default=0.04, help='how far apart the simulated vertices are, in metres')
    parser.add_argument('--pattern', default='', help='the UV map that is the flat pattern')
    parser.add_argument('--blend', action='store_true', help='save each as a .blend too, to paint')
    arguments = parser.parse_args(sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else [])
    arguments.wearer = os.path.abspath(arguments.wearer)
    os.makedirs(arguments.out, exist_ok=True)
    sys.path.insert(0, os.path.join(HERE, 'addons'))
    failed = 0
    for path in arguments.garments:
        try:
            failed += not bring(os.path.abspath(path), arguments)
        except Exception as error:
            # The add-on's own errors say what is wrong with the garment.
            print(f'{path}: REFUSED: {error}')
            if type(error).__name__ != 'ClothesError':
                traceback.print_exc(file=sys.stdout)
            failed += 1
    sys.stdout.flush()
    os._exit(1 if failed else 0)


main()
