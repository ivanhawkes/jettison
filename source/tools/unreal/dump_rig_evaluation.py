# Dumps what Unreal evaluates for a MetaHuman's face, for J81d's check of the engine's RigLogic
# against Unreal's (docs/characters.md, "J81d. Checked against Unreal"): each frame of an Animation
# Sequence baked from the face's control-board track, its joints' transforms relative to their
# parents and the value of every float curve on it, the controls (CTRL_expressions_*) and the shapes'
# weights both. Run it in Unreal's Output Log with the console set to Python:
#
#   py "<checkout>/source/tools/unreal/dump_rig_evaluation.py" /Game/<path>/<baked sequence> <out.json>
#
# Values are written as Unreal holds them (centimetres, Unreal's axes, quaternions x, y, z, w); the
# check converts them, as the cook converts the DNA. The script ends by saying whether the bake holds
# RigLogic's output or only the controls it was given.
import json
import os
import sys

import unreal

# A joint whose translation or rotation component differs from frame 0's by more than this has moved:
# above the noise of a bake, far below any expression's.
MOVED = 1e-4
CONTROL_PREFIX = 'CTRL_'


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


def key_count(library, sequence):
    # UE 5 counts frames as intervals; its keys are one more.
    if hasattr(library, 'get_num_keys'):
        return library.get_num_keys(sequence)
    return library.get_num_frames(sequence) + 1


def main(argv):
    if len(argv) != 3:
        unreal.log_error('usage: dump_rig_evaluation.py <baked sequence asset path> <out.json>')
        return 2
    asset, out = argv[1], os.path.expanduser(argv[2])
    sequence = unreal.EditorAssetLibrary.load_asset(asset)
    if not isinstance(sequence, unreal.AnimSequence):
        unreal.log_error(f'dump_rig_evaluation: {asset} is not an Animation Sequence')
        return 1

    library = unreal.AnimationLibrary
    bones = [str(name) for name in library.get_animation_track_names(sequence)]
    curves = [str(name) for name in
              library.get_animation_curve_names(sequence, unreal.RawCurveTrackTypes.RCT_FLOAT)]
    keys = {}
    for name in curves:
        times, values = library.get_float_keys(sequence, name)
        keys[name] = (list(times), list(values))

    frames = []
    for frame in range(key_count(library, sequence)):
        time = library.get_time_at_frame(sequence, frame)
        poses = library.get_bone_poses_for_frame(sequence, bones, frame, False)
        frames.append({
            'frame': frame,
            'time': time,
            'joints': {name: joint(pose) for name, pose in zip(bones, poses)},
            'curves': {name: sample(*keys[name], time) for name in curves},
        })

    shapes = [name for name in curves if not name.startswith(CONTROL_PREFIX)]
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
               f'({len(shapes)} not controls), {len(moving)} joints moving; written to {out}')
    if not shapes or not moving:
        unreal.log_warning('dump_rig_evaluation: the bake holds the controls alone, not RigLogic\'s '
                           'joints and shapes; read the face as it plays in Play In Editor instead')
        return 1
    return 0


if __name__ == '__main__':
    # Unreal's py command does not exit; the status is logged above.
    main(sys.argv)
