---
title: 'RigLogic checked against Unreal'
description: 'Joints and shapes against Unreal''s values'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-26'
    due: null
    dependencies: null
    references:
        - p6-ep-j81-riglogic-and-dna-in-the-engine
---

The engine's RigLogic checked against Unreal's values, J81d, the last step of
[J81](../../../characters.md#j81-riglogic-and-dna-in-the-engine).

<!--more-->

**Built:** `control_rig_dump` (`source/test/`), which evaluates a cooked head rig at given controls, and
`scripts/metahuman-rig-check.py`, which feeds it the `CTRL_expressions_*` curves of
`betty.rig-evaluation.json` and compares, at each of the 7 frames, each joint's local translation,
rotation and scale and each animated map's weight. Unreal's frame is converted in one function
(`from_unreal`): centimetres to metres, each joint's Y mirrored, and at the root the turn from Z up to
Y up. `scripts/metahuman-check.sh` runs it where the export holds the values. No engine fault was found,
and no engine code changed.

**Decided:** the check evaluates the rig alone, its quaternion inputs at rest, as Unreal's sequence
leaves the neck. A joint the rig drives is held; any other is reported against the cooked model's rest
and fails only if Unreal moves it. A leaf joint the bake holds at the mesh's origin is not compared
([what the export holds](../../../characters.md#j81-riglogic-and-dna-in-the-engine)). No shape weight is
compared, as her face mesh in Unreal has none.

**Tolerances:** 0.003 mm, 0.001 degrees, 0.00001 of scale and 0.000001 of a map's weight, at least four
times what was measured: a float holds 1 m to 6e-5 mm, and Unreal's bake and the cook's
conversion each round a few times. No compression of the bake shows at that size.

**Measured** (2026-12-26, Betty's export of 2026-12-06, cooked afresh). Of 875 joints, the head rig drives
840 at its finest level; 287 sit at the origin in the bake, so 553 driven joints are compared in each
frame (3,871 in all), with 82 maps a frame (574).

| Driven | Worst | Median |
| --- | --- | --- |
| Translation, mm | 0.000707 (`FACIAL_L_Sideburn5`, frame 5) | 0.00000062 |
| Rotation, degrees | 0.0000356 (`FACIAL_R_12IPV_NeckA6`, frame 5) | 0.0000074 |
| Scale | 0 | 0 |
| Map weight | 7.9e-11 (`head_wm1_normal_head_wm1_squintInner_L`, frame 5) | 0 |

| Frame | Translation worst / median, mm | Rotation worst / median, degrees |
| --- | --- | --- |
| 0, neutral | 0.00059 / 0.00000054 | 0.000032 / 0.0000070 |
| 1, jaw open | 0.00071 / 0.00000070 | 0.000036 / 0.0000074 |
| 2, brows raised | 0.00070 / 0.00000067 | 0.000032 / 0.0000082 |
| 3, mouth corners up | 0.00059 / 0.00000057 | 0.000032 / 0.0000069 |
| 4, left eye blinked | 0.00059 / 0.00000058 | 0.000032 / 0.0000069 |
| 5, all | 0.00071 / 0.00000073 | 0.000036 / 0.0000080 |
| 6, neutral | 0.00059 / 0.00000054 | 0.000032 / 0.0000070 |

The worst translations are three joints (`Sideburn5`, `Nose`, `EyeParallel`) near 0.0006 to 0.0007 mm;
the next is 0.000015 mm. **Not driven** (35 joints, the same in every frame, reported and not held): the
worst 1.05 mm (`FACIAL_C_FacialRoot`, then `Neck1Root` 0.86 and `Neck2Root` 0.69) and 0.047 degrees
(`spine_04`, `spine_03`), medians 0.0000018 mm and 0.000017 degrees. Unreal's own face DNA (the Unreal
project's `SKM_betty_FaceMesh_DNA`) holds `FacialRoot` and the neck roots as `head.dna` does, so the
2.8% is added in Unreal, past its DNA.

*Exit criterion, met:* the check passes outside the gate on Betty's joints and animated maps. It was seen
to fail with the export's jaw at 0.501 in place of 0.5 (125 translations, 186 rotations and 2 maps past),
and with a joint's Y not mirrored (3,805 translations past).

**Not checked:** shape weights (Unreal's mesh has none); controls beyond the six the clip sets; the body's
rig, its solvers and twists, and a head solver away from rest, which the sequence does not move; levels
other than the finest.
