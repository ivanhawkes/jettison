# Dumps what Unreal evaluates for a MetaHuman's face, for J81d's check of the engine's RigLogic
# against Unreal's (docs/characters.md, "J81d. Checked against Unreal"): each frame of an Animation
# Sequence baked from the face's control-board track, its joints' transforms relative to their
# parents and the value of every float curve on it, the controls (CTRL_expressions_*) and the shapes'
# weights both. Written for Unreal Engine 5.8. Run it in Unreal's Output Log with the console set to
# Cmd (with it set to Python, leave out the leading py); the steps are in J81d:
#
#   py "<checkout>/source/tools/unreal/dump-rig-evaluation.py" /Game/<path>/<baked sequence> <out.json>
#
# The sequence may be given as its path, as the Content Browser's Copy Reference gives it, or by its
# name alone, looked for under /Game; a path with nothing there names the sequences of its name.
#
# Values are written as Unreal holds them (centimetres, Unreal's axes, quaternions x, y, z, w); the
# check converts them, as the cook converts the DNA. The script ends by saying whether the bake holds
# RigLogic's output or only the controls it was given.
import json
import os
import re
import sys

import unreal

# The helpers the Unreal scripts share, beside this one.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from jettison_unreal import find_sequence, float_curves  # noqa: E402

# A joint whose translation or rotation component differs from frame 0's by more than this has moved:
# above the noise of a bake, far below any expression's.
MOVED = 1e-4
CONTROL_PREFIX = 'CTRL_'
# An animated map's weight: head_wm1_normal_head_wm1_jawOpen, head_cm1_color_head_wm1_blink_L.
MAP_CURVE = re.compile(r'^head_(?:wm|cm)\d+_', re.IGNORECASE)


def sample(times, values, time):
    """A curve's value at a time, linear between its keys and held past its ends."""
    if not times:
        return 0.0
    if time <= times[0]:
        return values[0]
    for index in range(1, len(times)):
        if time <= times[index]:
            span = times[index] - times[index - 1]
            weight = 0.0 if span <= 0.0 else (time - times[index - 1]) / span
            return values[index - 1] + (values[index] - values[index - 1]) * weight
    return values[-1]


def joint(transform):
    t, r, s = transform.translation, transform.rotation, transform.scale3d
    return {'translation': [t.x, t.y, t.z], 'rotation': [r.x, r.y, r.z, r.w], 'scale': [s.x, s.y, s.z]}


def moved(a, b):
    return any(abs(x - y) > MOVED for key in ('translation', 'rotation') for x, y in zip(a[key], b[key]))


def main(argv):
    if len(argv) != 3:
        unreal.log_error('usage: dump_rig_evaluation.py <baked sequence asset path> <out.json>')
        return 2
    out = os.path.expanduser(argv[2])
    found = find_sequence(argv[1], 'dump_rig_evaluation')
    if found is None:
        return 1
    asset, sequence = found

    library = unreal.AnimationLibrary
    bones = [str(name) for name in library.get_animation_track_names(sequence)]
    keys = float_curves(sequence)
    curves = list(keys)

    frames = []
    for frame in range(library.get_num_keys(sequence)):
        time = library.get_time_at_frame(sequence, frame)
        poses = library.get_bone_poses_for_frame(sequence, bones, frame, False)
        frames.append({
            'frame': frame,
            'time': time,
            'joints': {name: joint(pose) for name, pose in zip(bones, poses)},
            'curves': {name: sample(*keys[name], time) for name in curves},
        })

    # The curves that are neither controls nor the animated maps' weights (head_wm1_normal_...,
    # head_cm1_color_...) are the shapes'.
    maps = [name for name in curves if MAP_CURVE.match(name)]
    shapes = [name for name in curves if not name.startswith(CONTROL_PREFIX) and name not in maps]
    moving = sorted({name for later in frames[1:] for name in bones
                     if moved(later['joints'][name], frames[0]['joints'][name])})
    with open(out, 'w') as file:
        json.dump({
            'asset': asset,
            'engine': unreal.SystemLibrary.get_engine_version(),
            'units': 'Unreal: centimetres, its axes; rotations as quaternions x, y, z, w; '
                     'joints relative to their parents',
            'frames': frames,
        }, file, indent=1)

    unreal.log(f'dump_rig_evaluation: {len(frames)} frames, {len(bones)} joints, {len(curves)} curves '
               f'({len(curves) - len(maps) - len(shapes)} controls, {len(maps)} animated maps, '
               f'{len(shapes)} shapes), {len(moving)} joints moving; written to {out}')
    if not moving:
        unreal.log_warning('dump_rig_evaluation: no joint moves: the bake holds the controls alone, not '
                           'RigLogic\'s output; read the face as it plays in Play In Editor instead')
        return 1
    if not shapes:
        # A MetaHuman assembled without morph targets (Betty's, 5.8) moves its face by joints alone,
        # and its bake has no shape weight to hold.
        unreal.log_warning('dump_rig_evaluation: no shape weights: the face mesh has no morph targets '
                           '(its Morph Target Preview lists none), or the bake left them out (bake '
                           'again with Export Morph Targets on); joints and animated maps are written')
    return 0


if __name__ == '__main__':
    # Unreal's py command does not exit; the status is logged above.
    main(sys.argv)
