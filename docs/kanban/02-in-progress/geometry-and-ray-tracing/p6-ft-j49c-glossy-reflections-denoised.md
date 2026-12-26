---
title: 'Glossy reflections, denoised'
description: 'Rough reflections on the frame history'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j49a-motion-history-and-temporal-aa
    references:
        - p6-ep-j49-temporal-foundation-glossy-reflections
---

Reflections by rays above J47's roughness cut-off, steadied on J49a's history.

<!--more-->

## What was built

[Glossy reflections](../../../rendering.md#glossy-reflections): `render.glossyReflections` and `--glossy-reflections <off | on | high>`, off by
default. The opaque pass leaves a rough pixel's normal, roughness and weight; five passes trace, tell what has changed, steady, blur and
lay the reflection over the frame. `on` and `high` are the same passes with other numbers. Fourteen tests
(`GlossyReflectionTests.cpp`), the rendered ones at both levels; `reflections-glossy` and `reflections-high` are the reference views.

## What remains

The last part of the exit criterion, and two faults that show in motion:

- **What keeps moving trails.** The step test passes: what has jumped away is gone within eight frames. A white plate that slides by a tenth
  of a metre a frame leaves up to 0.25 of the display's white behind it at `on` and 0.14 at `high`, in a mirror of roughness 0.45, where the
  plate itself is 0.65; 0.14 and 0.07 at 0.3. The change is looked for in one frame at a time, and there it is within chance.
- **Blotches at the foot of the bench's wall** come and go, by up to ten of the display's 255 steps at `on` and four at `high`: the
  sun's and the lamp's highlights in the polished deck, met by few rays.
- **Faint streaks on the corridor's dark walls**, 0.7 of a step at `on` and 0.5 at `high`.

Tried on each and not kept:

| Fault | Tried | What came of it |
| --- | --- | --- |
| The trail | A tile's mean lag over some seven frames, with its sign | 0.14 left at `on`, 0.10 at `high`; at `on` a small bright thing's light 1.14 of what is due, past the test's bound |
| The trail | The same in deviations, each frame's held to two | 0.16 and 0.11; 1.110 at `on`, where the bound is 1.105. `high` passes |
| The blotches | A hit no smoother than the ray's own cone, and than the whole lobe | Worse: the light `kMostGlossyLight` cut off comes back as more of them |
| The streaks | The rays' places by the texel and the frame, not by the pixel | 1.4 steps |
| The streaks | Sobol's sequence over each tile of 8 by 8 | 1.1 steps |

## What was settled

- **The tracing has a pass of its own**, not the lit programs as first asked, [and why](../../../decisions.md#rendering).
- **`on` cleans at the rays' own size.** [The table below](#what-it-costs) has what else was tried on the way to it.
- **The reach is 0.6 at both levels.** At 0.45 the corridor, whose walls are that rough, paid all of the cost and showed nothing.
- **In house, not FidelityFX's denoiser**, read this time, not run: [the reasons](../../../decisions.md#rendering).

## Exit criterion

- **The room in the wall to the cut-off**: seen, and tested against 16384 rays a pixel at roughnesses 0.3 and 0.45 and three distances: the
  light within 2 % at one and two metres, and up to 7 % less a quarter of a metre from the wall, where the edge is 11 pixels wide for 5.
- **No noise in a still frame**: from one frame to the next no pixel of the tests changes by more than 0.008 of white, or 0.015 over twelve
  frames. The blotches and streaks above are what is seen.
- **No line where it ends**: each range is eased into the next, tested; none seen on the wall.
- **A moving thing's reflection does not trail**: **not met**, as above.
- **Off, no change**: 48 named views, those with mirrors, glass, eyes, coats and rays among them, are the same to the byte as before the card.
- **The cost**: at `on` within its target.

## What it costs

Offscreen at 2560 x 1440, Release, the machine quiet (2026-12-26). The whole frame in GPU milliseconds, the mean of 300.

| Scene | 5060 Ti, off | `on` | `high` | 5070 Ti, off | `on` | `high` |
| --- | --- | --- | --- | --- | --- | --- |
| `interior-polished` | 3.78 | 5.55 (+1.77) | 8.14 (+4.36) | 2.03 | 3.01 | 4.39 |
| `reflections` | 2.95 | 3.39 (+0.43) | 3.91 (+0.95) | 1.59 | 1.86 | 2.15 |
| `polished-hull` | 2.39 | 3.09 (+0.71) | 3.93 (+1.54) | 1.30 | 1.70 | 2.19 |
| `figures` | 1.73 | 1.91 (+0.18) | 2.11 (+0.38) | 0.96 | 1.09 | 1.22 |
| The corridor with every wall at 0.5 | 4.09 | 5.84 (+1.75) | 8.26 (+4.17) | 2.12 | 3.06 | 4.36 |

With no rays at all the first three take 2.64, 2.53 and 2.34 on the 5060 Ti, and 1.56, 1.43 and 1.28 on the 5070 Ti. Off costs what it did
before the card. Sharp reflections alone cost 0.01 to 0.37 ms at 1080p on the 5060 Ti.

What the corridor cost more on the 5060 Ti on the way:

| What | More than off | |
| --- | --- | --- |
| Traced in the lit program, a ray a pixel; for half; for a quarter | 5.2; 4.8; 4.3 ms | Dropped: its code costs more than its rays |
| One light's shadow ray a hit | No less | Dropped |
| A pass of its own, a ray a pixel | 4.3 ms | `high` |
| A ray for a quarter of the pixels, cleaned at every pixel | 1.97 ms | Dropped: noisier in motion than the next |
| For half, cleaned at half | 2.87 ms | Dropped |
| For a quarter, cleaned at a quarter | 1.77 ms | `on` |
| The reach at 0.45; at 0.39 | 1.98; 0.26 ms, before the clean-up shrank | Not needed |
| The change looked for with half the rays | 0.1 ms less | Dropped: a trail |

**In motion**, a camera that turns by 0.002 to 0.004 of a radian a frame: from one frame to the next a rough wall's pixels differ, by what is
no part of the turn, by 0.21 to 0.32 of a display's step at `on` and 0.18 to 0.31 at `high`.

## What is known

- A ray counts for sixteen times the display's white at most, so a brighter small thing is mirrored too dark.
- The images, some 156 MiB at 1440p (reckoned), are as large at `on` as at `high`, which uses four times as much of the history's.
- A game that lists the settings by their keys, as Manifest's video panel does, has a new one to list.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
