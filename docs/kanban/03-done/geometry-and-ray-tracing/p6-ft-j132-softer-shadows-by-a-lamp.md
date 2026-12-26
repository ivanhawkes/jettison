---
title: 'Softer shadows by a lamp'
description: 'A lamp with a size, its shadow with an edge'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-26'
    due: null
    dependencies:
        - p6-ft-j49b-soft-sun-shadows-denoised
    references:
        - p6-ft-j45-ray-traced-local-shadows
        - p6-ft-j59c-alpha-tested-geometry-for-ray-queries
---

A lamp with a size, and its shadow with an edge as wide as that makes it.

<!--more-->

## What was built

[Soft shadows by a lamp](../../../rendering.md#soft-shadows-by-a-lamp): `size` on `Scene::LightComponent` and a scene file's
`light`, metres across, 0 by default; and J49b's five passes run again for one lamp a pixel, on the setting they had. Their
programs are shared, three of them built again with `LAMP`, the first of which says which lamp too. Seven tests
(`SoftShadowTests.cpp`), four of them rendered; `lamps.yaml`'s spot has a size, and `lamps-soft` is its reference view.

## What was settled

- **The strongest lamp there, not the nearest**, [and why](../../../decisions.md#rendering): light falls to nothing evenly
  where a lamp's range or cone ends, and nearness does not.
- **The choice shows no line**, since the soft shadow goes to the hard one towards where another lamp is as strong. With that left out
  the light along a shadow's edge jumped by 0.12 from one pixel to the next; with it, by under 0.04. One lamp for the whole
  view was not needed. The price is a hard edge between two lamps as strong.
- **Skin keeps its own ray beside the mask.** Without it the fold of a lid is a black line. So a face is no cheaper by it, and hair,
  dear already, is as it was.
- **What a ray's start is worked out by is left beside the object's ID**, not one length as for the sun: which lamp it is for is not
  known until the passes after.
- **A quarter of a wide edge's blur stays** once the history is whole. Without it the wall behind Betty, by a lamp half a
  metre across, had a grain of 0.97 of 255 on the mean; with it 0.43.

## Exit criterion

- **Wider with the lamp's size, sharp where it touches**: tested on a wall for two sizes and three distances of
  the caster, to two pixels of what the lamp's two sides throw; and seen behind Betty by a lamp 0.2 and 0.5 m across.
- **Still in a still scene, and trails nothing**: tested, as the sun's are; a caster's shadow is gone by the ninth frame.
- **No size, no change**: 23 named views, those with lamps among them, and four lamp scenes with the setting on, are the same
  to the byte as before it.
- **The cost on both cards**: [measured](#what-it-costs).

## What it costs

J59c's two scenes, offscreen at 1920 x 1080, Release, effects by rays, everyday hair, the lamp 0.2 m across, the lanes' work stopped
(2026-12-26). The whole frame in GPU milliseconds, the mean of 300, and in brackets the opaque pass and the lamp's five.

| Scene | 5060 Ti, hard | Soft | 5070 Ti, hard | Soft |
| --- | --- | --- | --- | --- |
| The portrait by a lamp | 4.99 (3.04; 0) | 5.96 (2.84; 1.12) | 2.74 (1.66; 0) | 3.25 (1.53; 0.62) |
| Her hair close, by a lamp | 13.24 (10.21; 0) | 15.68 (10.01; 2.50) | 7.07 (5.45; 0) | 8.30 (5.35; 1.28) |

So it adds about a fifth to a frame by a lamp: 0.97 and 2.44 ms on the 5060 Ti, 0.51 and 1.23 on the 5070 Ti.

## What is left

- Hair is traced from in the lamp's pass though it takes nothing from it (`shortcut:` in `shadow_rays.frag`): the first thing to
  save, since her hair close is where it costs most.
- The setting's images for a lamp, some 74 MiB at 1440p (reckoned), are there in a scene with no sized lamp too.
- A lamp's highlight is still a point's, whatever its size.
- No test holds that one lamp's history is not read for another: where the choice changes the shadow is all but hard, so it would
  not be seen.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
