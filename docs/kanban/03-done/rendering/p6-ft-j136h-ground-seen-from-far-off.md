---
title: 'Ground seen from far off'
description: 'One small colour image a tile'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies:
        - p6-ft-j136f-ground-painted-and-blended
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136b-plants-by-the-thousand
        - p4-ep-j135-bounced-light
        - p0-ft-j169-far-ground-painted-over
---

Hills that show no repeats, and one cheap answer to what colour the ground is.

<!--more-->

[As built](../../../terrain.md#far-off).

- **The cook** (`source/tools/cook/FarGround.cpp`) makes an image a tile, by the ground program's own blend
  (`include/ground_blend.glsl`, which both compile), with each material laid in patches from places of its own, so that nothing
  repeats. Its alpha is the materials' occlusion times the share of sky seen. A cluster has one of 512 made from its tiles', and a
  material for its far model ([J136g](p6-ft-j136g-ground-in-many-tiles.md)).
- **The ground's program** (`GroundSeen`) goes from the blend to it between 40 and 200 m. The materials' light and dark finer
  than its texels lie over it until 400 to 800 m, for without them the middle distances looked out of focus.
- **A ray's hit** reads it and nothing else, by way of the `Ground` hit there was.

**Decided** ([rendering](../../../decisions.md#rendering)): by distance and not by a texel's size on the screen; the finer half kept from the
materials; not encoded, for the joins.

**Met:**

- From 200 m to 1 km no repeat could be made out on rock or grass, in stills from four places and frames of a camera driving from 400 m to 20.
- A mirror shows the hills brown, grey and green as they are seen directly, where they were purplish grey.
- Lit ground far off keeps the colour it had within some 3% of linear light in what was measured, but for dirt's blue, 5% off at worst. Shaded rock is 6 to 8% darker than before, by the sky it does not see.
- Tiles' images are the same to the byte on their joins, and nothing in one repeats (`cook`).

**Far ground costs less than near**, timed on 2026-12-28: 1.14 ms of the opaque pass against 1.83 with three materials blended, and
0.78 against 0.92 with one ([measured](../../../terrain.md#measured)).

**Left out:** painting the far image over, and the tint of near ground that only that needs, went to
[J169](../../02-in-progress/rendering/p0-ft-j169-far-ground-painted-over.md). Plants take their tint from the image in J136b.

**Known:** the edges between materials are soft from 160 m to some 400. From 120 to 160 m the rock's repeat can still be faintly made out. The
images add 1.4 MB a tile, 22 a cluster of 16 tiles. A stroke of paint takes the cook 1.6 s where it took 0.7.
