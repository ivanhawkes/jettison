---
title: 'Lit surfaces cheaper by rays'
description: 'What rays in the big shaders cost'
date: '2026-12-31'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ft-j209-coloured-shadows-through-glass
        - p6-ft-j136e-water
---

In the lounge the opaque pass is 9.56 ms of a frame of 13.21 on the RTX 5060 Ti at 2560x1440, all by rays: the largest thing in it.

<!--more-->

## What was measured

On the RTX 5070 Ti, `sequence two-rooms` at 14 s, 2560x1440, medians of 3 (2026-12-31), the opaque pass in ms:

| What is on | Opaque |
|---|---|
| All by rays | 5.02 |
| No reflections | 3.90 |
| No rays for the lamps' shadows, the program else the same | 4.59 |
| No ray for a lamp whose light there is too faint to see | 5.42 |
| No ray shadows: the program without rays, all eight lamps still shaded | 1.77 |

- **The lamps' rays are not the cost:** four a pixel are 0.40.
- **To work a lamp's light out before its ray is dearer** than the rays it saves: what is held across a trace takes registers from every pixel.
- **What is left, over 1.5 ms,** goes with the program that holds the rays and not with any one of them. Read as the registers a shader of this size needs once it traces; not proved.
- **A loop about the pane's ray says the same** (J209, a trial not kept): rays to the rim of the sun, asked for only at a soft shadow's edge, made a frame in the lounge 7.01 to 7.50 ms and at its window 5.61 to 5.97
  with soft shadows off, when none of them is traced.
- What glass mirrors says the same: the ray itself is next to nothing, and lighting what it meets is nearly all of it.

## What remains

- **Prove the cause** by NVIDIA's own counts of registers and spills for `mesh_rays.frag`, if a tool here gives them, or by a program that traces and shades nothing.
- **The lamps' and the sun's shadows in a pass before,** each lamp's reach in a few bits a pixel, as [soft shadows](../../../rendering.md) have a mask now, so that the opaque pass only reads them. What coloured panes need of it, and what a pixel with more than four lamps gets.
- **What is mirrored in a pass after,** at half size everyday, by the pass water has (J136e) and flat glass is to have.
- **Then the opaque program holds no ray.** Weigh it for hair, skin and leaves, which trace more.

**Done when** the lounge's opaque pass by rays is within 1 ms of the one without on the RTX 5070 Ti, the passes that took its work counted in, with no picture worse.
