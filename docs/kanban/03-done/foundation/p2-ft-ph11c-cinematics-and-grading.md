---
title: 'Cinematics and grading'
description: 'Phase 11c'
date: '2026-11-13'
author: Ivan Hawkes
params:
    completionDate: '2026-11-13'
    due: null
    dependencies: null
    references:
        - p2-ep-ph11-scripting-and-shipping
---

Phase 11c, cinematics and grading.

<!--more-->

## Work

Done 2026-11-13. Catalogue entry 30, and entry 18's cinematic camera. The colour grade
(`render/ColourGrade.h`, `Scene::ColourGradeComponent`): a `.cube`'s 3D table, read on the I/O
worker as a resource (`grades/`) and uploaded as a 3D image, applied by the output pass after the
tonemap to the display's colours encoded sRGB, by a strength, under the fade and the UI
([decided](../../../decisions.md)); its lookup at texel centres in `post.glsl` (`LutCoordinate`),
held to the CPU's (`SampleLut`). Cinematics (`scene/Sequence.h`, `cinematics/`): sequences of shots,
each a rail of points in a role's frame flown at an even speed along a centripetal Catmull-Rom
spline, eased, looking at a point in another role's frame, its field of view from start to end
(`CameraPoseComponent::verticalFovDegrees`), cut or blended from the shot before; the game's camera
blended in and out over the rigs, which run under it, a blend moving the camera and the point it
looks at along lines ([decided](../../../decisions.md)); a fade, letterbox bars (the output pass's,
in whole rows) and events on a clip's timeline (`Animation::AdvanceClip`). `SequencePlayerComponent`
and `SequenceSystem`, after the camera rigs, binding roles by name and waiting for a role bound to
nothing yet. The shell binds the ship, its pad and its station, plays
`cinematics/dock.sequence.yaml` as the ship lands on a pad, cuts it short on Escape and hides the
flight readout under it; the console's `sequence <name> [seconds] | stop` and `grade <name>
[strength] | off`. `OrientationFromAngles` moves to `scene`
([cinematics](../../../animation.md#sequences), [colour
grading](../../../rendering-effects.md#colour-grading)).

## Exit criterion

Met: in the shell on Xvfb, the ship undocked and sent back by the console's `dock` landed on pad 1
of Ostra Highport and played the docking sequence ("Playing sequence 'dock' from 0.0 s"), with no
warning. Two reference frames, the same to the byte on every run: `dock-sequence`, the sequence 1.5
s in from the chase camera, the shuttle in frame as the camera swings round it and the bars drawn;
and `graded`, the orbit scene graded by the sample's `cold-light.cube`, which is within one level at
every pixel of `orbit.png` put through the table on the CPU (89% of its pixels moved by more than
two), every other reference unchanged. In the scene suite, a sequence read and every refusal of one;
a rail flown evenly through its points, on a line to within 0.3 mm in 20 m; the game's camera
blended in and handed back exactly, shots cut and blended, the bars and the fade; a rail riding a
turned, scaled frame 10^8 m out; and a player through the resource manager, waiting for its file and
its roles, hearing each event once and ending. In the render suite, `.cube` files read and refused,
and the lookup through a device's trilinear filter equal to the table's grade at 2, 17 and 33
entries a side. A grade costs the output pass 0.7 ms on lavapipe at 960 × 540 (1.1 to 1.8 ms).
