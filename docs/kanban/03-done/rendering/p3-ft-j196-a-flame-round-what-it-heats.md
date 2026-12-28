---
title: 'A flame round what it heats'
description: 'A wok that stands in its fire'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies:
        - p3-ft-j194-fire-of-any-colour
    references:
        - p4-ep-j145-richer-particles
---

The flames under a wok strike it, spread along its underside, climb its sides and curl over its rim (asked for by the user, 2026-12-28).

<!--more-->

Built on 2026-12-29.

## What was built

- **Flames with depth:** a particle's sheet may hold volumes in place of pictures ([rendering effects](../../../rendering-effects.md#flames-with-depth)). Each frame is a drum of heats, 96 by 96 by 48,
  and each pixel goes through it as far as the opaque surface, so whatever stands in the fire cuts it out by its own depth. It takes a `volume` in the material; nothing in the engine knows of a wok.
- **The wok and its fire:** `models/wok.glb`, made by `scripts/make-test-models.py`, is both the pan in `scene/fires.yaml` and the obstacle its flame was burnt round by `scripts/make-particle-sheets.py`
  (`wok-fire`). One particle is the whole fire, blue at its ports and orange where it climbs, from one sheet by one ramp. It takes the place of J194's sixteen jets, their cones and six licks.
- **How to make another** is on the [artists' page](../../../rendering-effects.md#a-flame-round-what-it-heats).

## What the engine lacked, and what each thing took

- **A volume in a sheet:** one material parameter, a vertex and a fragment shader (about 290 lines), two includes, one pipeline and its choice by the emitter's material, and the checks of a material that asks for one.
- **Temporal anti-aliasing held a thin line that a flame had since come over,** as dark dots along the rim. One condition in `temporal.frag`, for any light laid over a surface.
- **A burner's flame in the bake:** an obstacle, ports no two alike, and the heats evened among the cells beside the iron, which stand up it as steps.

## Why a volume

Each way was mocked up from 4, 25 and 50 degrees up against a fine march of the simulation itself:

- **Two pictures, before and behind,** are right from level alone. At 25 degrees the front one already lies over the pan's inside, and it does not foreshorten.
- **A skirt of mesh** loses the fire at the pan's two edges, where it is seen edge on, and has a lampshade's outline. Four nested ones show as four lines.
- **Slices round the axis** show as blades.
- **The volume** matched from all three, up to 60 degrees up as filmed, and nothing in it hangs on the height. The user kept it on condition of its cost (2026-12-29).

## What it costs

The transparent pass at 2560 x 1440, in ms, one fire; nothing where a scene has none. Other work ran on the machine, and the passes' own times on the card repeated to 0.005.

| View | Share of the frame | 5060 Ti | 5060 Ti at its best | 5070 Ti | 5070 Ti at its best |
| --- | --- | --- | --- | --- | --- |
| From 6 m | 1% | 0.04 | 0.08 | 0.03 | 0.06 |
| From 2.4 m, level | 5% | 0.15 | 0.40 | 0.08 | 0.21 |
| From 2.4 m, from above | 5% | 0.18 | 0.45 | 0.10 | 0.24 |
| From 1.7 m | 12% | 0.30 | - | - | - |
| From 1.5 m | - | - | 1.08 | - | - |
| From 1.2 m | 26% | 0.55 | 0.55 | 0.29 | - |
| Right up against it | 87% | 0.86 | 0.86 | 0.44 | - |
| From inside the pan | 16% | 0.54 | 0.54 | 0.28 | - |

- **Two and four at once,** from 3.5 m, where one is 0.08 (0.05 on the 5070 Ti): 0.14 and 0.21 (0.08 and 0.12). For a second in every minute a fire is drawn twice, as one particle gives over to the next.
- **Against J194's ring,** 0.152 from level at 2.4 m: 0.147. From above the ring was 0.089, for its flames stood edge on, and right before it 0.364 at 1.4 m, where the volume was 0.44 before its last changes.
- **What bounds it:** samples are ten texels apart, so no ray has more than twelve, or 48 beside an edge. At its best (`render.fineSmoke`) each pixel takes all 48, until a texel is 16 pixels wide, from where it shares as everyday.
- **The stripes' cure** cost nothing that can be measured: the four pixels of a quad take samples between one another's, every other quad halfway between those, changing over each frame. Samples close enough to do without cost four times as much.
- **Memory:** 9 MiB on the card for the sheet, 1.4 MB on disk, 2.9 MB as its PNG. The two sheets of J194 are 0.5 and 0.7 MB on disk.
- **The bake:** 19 minutes on four threads, 128 cells a side, 104 frames.

## Exit criterion, as met

- What the engine needed and what it costs are above.
- Filmed by night at 2560 x 1440, the camera going 140 degrees round it from 2, 34 and 60 degrees up: `build/show/wok-in-its-fire-3`. The fire is at the front, the edges and the back, and no straight cut was found in six frames of each.
- It costs no more than the ring from level, where that was measured for J194; it costs twice as much from above.
- The reference view `fires` moves, being this scene. `effects`, `effects-sun-rays`, `fire`, `fire-fine-rays`, `eye-angle` and `soft-hair-cinematic` move by 1 to 20 pixels of more than 5 in 255, by the condition in `temporal.frag` alone:
  with it taken out and all else in, each is its old reference.

## What is left

- Faint rows on the pan's side from level, which are the simulation's cells, and a faint crosshatch in the blue jets while the camera moves.
- The flame does not know of a thing it was not burnt round, nor of the wind. For what moves, [J145c](../../01-to-do/rendering/p4-ft-j145c-particles-pushed-and-stopped.md).
