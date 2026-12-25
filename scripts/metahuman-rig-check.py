#!/usr/bin/env python3
"""J81d's check of the engine's RigLogic against Unreal's (docs/characters.md, "J81d. Checked against
Unreal"): the engine is fed the control curves of Unreal's export and, at each of its frames, the joints
its face's rig drives and every animated map's weight compared with what Unreal evaluated.

    metahuman-rig-check.py <control_rig_dump> <model.glb> <head.rig> <export.json>

The model and the rig are cooked from the export the values were taken from. A joint the rig drives is
held to the tolerances. Any other is as the model has it, and its difference reported, not held: no
RigLogic evaluates it, and Unreal poses it from its skeleton (J81d's card).

Exit 1 when a value is past its tolerance, Unreal moves a joint the rig does not drive, the export and
the engine do not name the same things, or there is nothing to compare.
"""
import json
import math
import statistics
import struct
import subprocess
import sys

CONTROL_PREFIX = "CTRL_expressions_"
MAP_PREFIXES = ("head_wm", "head_cm")
METRES_PER_CENTIMETRE = 0.01
# A leaf joint no vertex of Unreal's mesh weighs is not posed, and its bake holds it at the mesh's
# origin, unturned: one this near (centimetres, degrees) holds no value. No face joint is within 1 m.
UNPOSED_CENTIMETRES = 1.0
UNPOSED_DEGREES = 0.1

# The greatest difference passed, a few times what was measured (J81d's card), which is rounding: a
# float holds 1 m to 6e-5 mm and a unit quaternion to about 1e-5 degrees, and the bake and the cook's
# conversion each round a few times.
TRANSLATION_MM = 0.003
ROTATION_DEGREES = 0.001
SCALE = 1e-5
MAP = 1e-6
# A joint of Unreal's that differs between two frames by more than this (centimetres, degrees, scale) has
# moved: above the bake's rounding, far below any expression.
MOVED = 0.001


def from_unreal(name, joint):
    """A joint of Unreal's (centimetres, left-handed, Z up) relative to its parent, as the engine has it
    (metres, right-handed, Y up): each joint's Y mirrored, so a rotation's X and Z turn about. The root
    also carries the turn from Z up to Y up, which everything under it inherits."""
    x, y, z = joint["translation"]
    qx, qy, qz, qw = joint["rotation"]
    translation = [x * METRES_PER_CENTIMETRE, -y * METRES_PER_CENTIMETRE, z * METRES_PER_CENTIMETRE]
    rotation = [-qx, qy, -qz, qw]
    if name == "root":
        # A quarter turn back about X before the joint's own.
        rotation = multiply([-math.sqrt(0.5), 0.0, 0.0, math.sqrt(0.5)], rotation)
        translation = [translation[0], translation[2], -translation[1]]
    return translation, rotation, joint["scale"]


def multiply(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return [aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz]


def angle(a, b):
    """Degrees between two rotations, whatever their quaternions' signs and lengths."""
    na = math.hypot(*a)
    nb = math.hypot(*b)
    sign = 1.0 if sum(x * y for x, y in zip(a, b)) >= 0.0 else -1.0
    # By the chord, not the arc cosine, which loses half a float's digits near no difference.
    chord = math.dist([v / na for v in a], [sign * v / nb for v in b])
    return math.degrees(4.0 * math.asin(min(1.0, chord / 2.0)))


def model_joints(path):
    """A glb's nodes at rest and their parents, by their names in lower case."""
    with open(path, "rb") as file:
        data = file.read()
    nodes = json.loads(data[20:20 + struct.unpack_from("<I", data, 12)[0]])["nodes"]
    rest = {node.get("name", "").lower(): (node.get("translation", [0.0] * 3),
                                           node.get("rotation", [0.0, 0.0, 0.0, 1.0]),
                                           node.get("scale", [1.0] * 3))
            for node in nodes}
    parents = {nodes[child].get("name", "").lower(): node.get("name", "").lower()
               for node in nodes for child in node.get("children", [])}
    return rest, parents


def unposed(joints, parents):
    """The leaf joints of a frame of Unreal's that sit at its mesh's origin, unturned."""
    placed = {}

    def place(name):
        if name not in placed:
            position, turn = ([0.0] * 3, [0.0, 0.0, 0.0, 1.0])
            if parents.get(name) in joints:
                position, turn = place(parents[name])
            local = joints[name]
            conjugate = [-turn[0], -turn[1], -turn[2], turn[3]]
            moved = multiply(multiply(turn, [*local["translation"], 0.0]), conjugate)
            placed[name] = ([p + m for p, m in zip(position, moved)], multiply(turn, local["rotation"]))
        return placed[name]

    found = set()
    for name in joints.keys() - set(parents.values()):
        position, turn = place(name)
        if math.hypot(*position) < UNPOSED_CENTIMETRES and angle(turn, [0, 0, 0, 1]) < UNPOSED_DEGREES:
            found.add(name)
    return found


def evaluate(tool, rig, frames):
    """The engine's driven joints and maps at each frame's controls."""
    settings = "".join(
        " ".join(f"CTRL_expressions.{name[len(CONTROL_PREFIX):]}={value!r}"
                 for name, value in frame["curves"].items() if name.startswith(CONTROL_PREFIX)) + "\n"
        for frame in frames)
    run = subprocess.run([tool, rig], input=settings, capture_output=True, text=True)
    if run.returncode != 0:
        sys.exit(run.stderr.strip() or f"control_rig_dump: exit {run.returncode}")
    posed = []
    for line in run.stdout.splitlines():
        kind, *words = line.split()
        if kind == "frame":
            posed.append(({}, {}))
        elif kind == "joint":
            values = [float(word) for word in words[1:]]
            # Unreal's names are FNames, which it matches and writes whatever their case.
            posed[-1][0][words[0].lower()] = (values[:3], values[3:7], values[7:])
        else:
            # Unreal's curve of the DNA's map head_wm1_normal.head_wm1_jawOpen.
            posed[-1][1][words[0].replace(".", "_")] = float(words[1])
    return posed


def moved(a, b):
    return (math.dist(a["translation"], b["translation"]) > MOVED
            or angle(a["rotation"], b["rotation"]) > MOVED or math.dist(a["scale"], b["scale"]) > MOVED)


def main(argv):
    if len(argv) != 5:
        sys.exit(__doc__)
    tool, model, rig, export = argv[1:]
    with open(export) as file:
        frames = json.load(file)["frames"]
    posed = evaluate(tool, rig, frames)
    if not frames or len(posed) != len(frames):
        sys.exit(f"metahuman-rig-check: {len(frames)} frames exported, {len(posed)} evaluated")
    exported = [{name.lower(): joint for name, joint in frame["joints"].items()} for frame in frames]
    rest, parents = model_joints(model)

    tolerances = {
        "translation (mm)": TRANSLATION_MM, "rotation (deg)": ROTATION_DEGREES, "scale": SCALE, "map weight": MAP,
        "undriven translation (mm, not held)": math.inf, "undriven rotation (deg, not held)": math.inf,
        "undriven scale (not held)": math.inf}
    errors = {kind: [] for kind in tolerances}  # (error, frame, name)
    missing = set()
    undriven = set()
    skipped = []
    for frame, joints, (driven, maps) in zip(frames, exported, posed):
        number = frame["frame"]
        missing.update(f"joint {name}" for name in (driven.keys() - joints.keys()) | (joints.keys() - rest.keys()))
        not_posed = unposed(joints, parents)
        skipped.append(len(not_posed))
        for name, joint in joints.items():
            if name in not_posed or name not in rest:
                continue
            translation, rotation, scale = from_unreal(name, joint)
            prefix, suffix = "", ""
            ours = driven.get(name)
            if ours is None:
                prefix, suffix, ours = "undriven ", ", not held", rest[name]
                if moved(joint, exported[0][name]):
                    undriven.add(name)
            errors[f"{prefix}translation (mm{suffix})"].append(
                (1000.0 * math.dist(translation, ours[0]), number, name))
            errors[f"{prefix}rotation (deg{suffix})"].append((angle(rotation, ours[1]), number, name))
            errors["scale" if not prefix else "undriven scale (not held)"].append(
                (max(abs(a - b) for a, b in zip(scale, ours[2])), number, name))
        theirs = {name: value for name, value in frame["curves"].items() if name.startswith(MAP_PREFIXES)}
        missing.update(f"map {name}" for name in theirs.keys() - maps.keys())
        # A map Unreal's frame has no curve for is one it weighed 0.
        for name, value in maps.items():
            errors["map weight"].append((abs(theirs.get(name, 0.0) - value), number, name))

    failed = bool(missing or undriven)
    if undriven:
        print(f"metahuman-rig-check: Unreal moves {len(undriven)} joints the engine's rig does not drive: "
              f"{sorted(undriven)[:8]}")
    if missing:
        print(f"metahuman-rig-check: named on one side only, {len(missing)}: {sorted(missing)[:8]}")
    print(f"metahuman-rig-check: {len(exported[0])} joints of Unreal's, {len(posed[0][0])} of them driven by the "
          f"face's rig; {max(skipped)} at its mesh's origin, not posed by Unreal and not compared")
    for kind, found in errors.items():
        if not found:
            sys.exit(f"metahuman-rig-check: nothing to compare of {kind}")
        worst = max(found)
        past = [entry for entry in found if not entry[0] <= tolerances[kind]]
        failed = failed or bool(past)
        print(f"metahuman-rig-check: {kind}: {len(found)} compared, worst {worst[0]:.3g} "
              f"({worst[2]}, frame {worst[1]}), median {statistics.median(e for e, _, _ in found):.3g}, "
              f"{len(past)} past {tolerances[kind]}")
        by_frame = {number: [e for e, f, _ in found if f == number] for number in sorted({f for _, f, _ in found})}
        print("  worst/median by frame: " + ", ".join(
            f"{number}: {max(e):.2g}/{statistics.median(e):.2g}" for number, e in by_frame.items()))
        worst_of = {}
        for error, _, name in found:
            worst_of[name] = max(error, worst_of.get(name, 0.0))
        print("  worst joints or maps: " + ", ".join(
            f"{name} {error:.3g}" for name, error in sorted(worst_of.items(), key=lambda item: -item[1])[:5]))
    print("metahuman-rig-check: " + ("FAILED" if failed else "the engine's rig matches Unreal's"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
