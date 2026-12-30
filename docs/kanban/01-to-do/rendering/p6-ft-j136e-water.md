---
title: 'Water'
description: 'Waves, shores and what is seen below'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p0-ft-j136a-terrain
    references:
        - p6-ep-j136-ground-plants-and-water
        - p4-ep-j134-fog-and-light-shafts
---

Lakes, rivers and seas: a surface with waves, a shore, and what is seen through it.

<!--more-->

## What was built

**A lake seen from above, the everyday level** (2026-12-30): waves in the normal, a soft shore, what it mirrors by the cube or by rays, and its bed bent and coloured by depth. How it works is in
[rendering](../../../rendering.md#water), and its scene is `scene/lake.yaml`. Drawn on lavapipe and on the RTX 5070 Ti, by rays and without, hazed and through a lens, with nothing from the validation layer.

## The budget

At 1440p on the RTX 5060 Ti, with water over the whole view: 0.5 ms for the everyday level and 1.5 ms for the full one. **It is not measured there yet.** On the RTX 5070 Ti, the faster card, it is
[0.88](../../../rendering.md#water) by rays, so the everyday mark is not met: as built it is nearer the full level, and what would make it cheaper is no mirrored ray, which is 0.23 of 0.57 from the shore.

## What remains

- **The timings on the RTX 5060 Ti.**
- **Waves that rise,** to a sea's swell: vertices moved, each one's place last frame given with it for the motion. A river's flow.
- **The two levels,** and the switch between them: the everyday one within its mark, and the full one with the view into the water by a ray. Now it is found by the depth on the screen, which has no bed behind a thing wider
  than 0.75 m, none past the frame's edge, and leaves a ragged edge by a post's sides.
- **Seen from close to the surface** the edges of what is bent leave fine lines for a few frames, since temporal anti-aliasing does not know how they moved.
- **A lake in pieces,** or bounds closer than a ball: beside one, with none in view, the copy still costs 0.08 ms.
- **The shore:** foam, and wet ground.
- **In what else sees it:** no ray hits the water, so a mirror shows the bed without it.
- **Below it** is [fog](../../00-epics/rendering/p4-ep-j134-fog-and-light-shafts.md) of another colour, with the
  light's pattern on the bed.
- **Floating** is the simulation's, which is the same on every machine: it needs waves worked out there, not read back
  from the GPU. [Scope](../../../scope.md#physics) has water and wind out as forces, and the game that floats a boat
  settles that.

**Done when** the first game's water is drawn within its budget, and seen from above, from below and across the line
between.
