---
title: 'The render suite takes twenty minutes'
description: 'Its slowest cases made quick again'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references: null
---

The render suite was 46 seconds of the gate on 2026-12-23 and came to twenty minutes of it by the 27th.

<!--more-->

## What it was

**No frame got dearer, there were more of them.** A plain frame of a test's stage took 0.65 s of processor time before
[J49d](../geometry-and-ray-tracing/p6-ft-j49d-temporal-aa-the-default-msaa-gone.md) and 0.7 after it, most of the difference
the resolve's own, and the same after J132, J49c and J133b, which it uses none of. The time was in four things:

- every frame was 1920 by 1080, on a device that pays for each pixel;
- a stage settled for 48 frames before a case set its own scene, and 48 again after;
- every setting of a case made a renderer, some two seconds, most of it compiling programs;
- all of it ran one case after another, in one process.

## Built

**Done 2026-12-27.** Tests, CMake and scripts alone; no engine code.

- A stage draws the middle 640 by 360 of the same frame, pixel for pixel, and 640 by 180 where a case looks at the middle row
  alone. The plates stand closer together to be in it.
- It draws four frames until a case has set its scene, and 48 once.
- A glossy case has one renderer for its levels and roughnesses. A frame with the clock held begins the history and the
  frames' turns again.
- The many-ray reference takes 4,096 rays for 16,384, within 0.011 of white of it.
- CTest runs the suite in eight parts (`TEST_PARTS` of `jettison_add_module`), on four lavapipe threads each. The
  sanitised run takes a suite's parts with it.

## Timed

In clang-debug on lavapipe, one after the other within the hour, the lane at a low priority. The suite before: 20 min 36 s,
289 minutes of processor time. After: 87 and 86 s, 20 minutes in user code. The dozen dearest cases, each by itself, elapsed and
processor seconds, before twice (the first earlier in the day, with another lane building) and after once:

| Case | Before | After |
| --- | --- | --- |
| Glossy: a hard change of exposure | 150, 1913; 135, 1936 | 14, 37 |
| Glossy: a small bright thing | 113, 1575; 102, 1639 | 32, 95 |
| Glossy: what keeps moving | 135, 1489; 105, 1552 | 20, 57 |
| Glossy: sharp enough for one ray | 120, 1040; 93, 1141 | 9, 20 |
| Glossy: a change of exposure leaves no light | 85, 1034; 73, 1024 | 14, 37 |
| Glossy: the sun in a polished floor | 66, 784; 58, 792 | 16, 41 |
| Glossy: a mirror passed by | 75, 767; 53, 815 | 12, 31 |
| Glossy: what many rays do | 62, 757; 60, 768 | 17, 48 |
| Soft shadows: a lamp's edge widens | 46, 614; 40, 624 | 13, 41 |
| Exposure: from a window to a passage | 38, 561; 36, 568 | 14, 43 |
| Glossy: a little too rough for one ray | 49, 521; 43, 553 | 7, 13 |
| Glossy: a change of level | 42, 479; 33, 516 | 9, 21 |

The dearest after, past those: a still glossy scene 12 s, where one lamp gives way to another 9, a lamp's still scene 8.

## The faults put back

Each made in the shader or the renderer, and the case seen to fail:

| Cases | Faults that fail them |
| --- | --- |
| Glossy | the lobe halved; a ray's light cut at four whites; chance taken for change; change never told, in two cases, and told from 4.5 deviations; the history not moved with the camera; a lobe spread from no roughness; a hit as smooth as it is; six tenths of the light; a texel nothing drew into; the last exposure's history, its unbounded light and its spread; glossy with no history |
| Soft shadows | a disc 1.3 times as wide; a blur that never ends; two frames of history and no blur, by the sun and by a lamp; change never told, by both; a lamp as far as the sun; softness up to the line between two lamps; soft with no history, by both; soft for a lamp with no size |
| Temporal | four frames of history; the jitter in the motion; what is blended moving as what is behind; glare averaged as shown; a spark with a history, and drawn before the resolve; what is gone held; a painted line held; a thin thing held apart from what is behind it; no cut for a camera moved or changed |
| Exposure | a lamp a twentieth too bright; the last exposure's history; a held value by no share; the dark metered; twice as fast to the dark; adapting with the clock held |

Caught neither before nor now, so nothing lost, and not mended here:

- **A change of level that keeps the other's history** passes: 0.03 of white off with the fault and without, where the bound is 0.15.
- A mirror's history read where the surface was rather than where its reflection was, a settled blur three times as wide, and a
  soft shadow's history of six frames.

## Found

**The glossy trail's bound holds on two turns of four.** At `on` a ray is for four pixels in turn, and how much a sliding plate leaves
depends on which it stops at: 0.05 to 0.11 of white over seven frames to stop at, in a whole frame, where the test's bound is 0.08. The
test stopped on one of the two that pass by chance, and still does, now saying so ([glossy reflections](../../../rendering.md#glossy-reflections)).

## Exit criterion

- **Under two minutes**: 87 s for the suite alone. Not seen inside a whole gate.
- **Each fault still fails a case**: all that failed one before, above.
- **The gate says how long it took**: CTest prints each part's time.
- **Nothing went to the weekly run.**

**Not checked:** the parts under the sanitisers, whose pattern was only seen to select them.

**Feature doc:** [unit tests](../../../build-and-gates.md#unit-tests).
