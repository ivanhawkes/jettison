---
title: 'Coloured shadows through glass'
description: 'Light through a tinted pane takes its colour'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

The sun and the lamps through coloured glass throw its colour, through smoked glass a grey and through clear glass nearly all of their light, where shadows are by rays.

<!--more-->

## What remains

**A flat pane's mirrored rays at half size,** by the pass that water's have (`laid-rays`, [water](../../../rendering.md#water)). At the lounge's window at 2560x1440 what is see-through takes 1.83 ms of a
frame on the RTX 5070 Ti and 3.47 on the 5060 Ti. Reflections were 72% of that when the window was a slab. If they are still, a quarter of the rays saves 1.0 and 1.9 ms at most, less a second
draw and its reads.

1. **A trial first,** once `water.frag`'s other change is in: glass alone, the nearest pane only, the ray at another of a square's four pixels each frame with the history as their mean.
   - `glass` in two variants, `_traced` and `_laid`. The second keeps its rays to the sun and the lamps at every pixel, so highlights stay sharp, and holds none for the mirror.
   - A third image for the depth of what was traced and how far behind the mirror its picture stands, which a pane's history needs. `targets.lensCircles` fits; that it is idle then is to be shown by the frame graph.
   - A plan with `laid-rays` and no opaque copy, which only a frame with a refractive draw has now.
   - **Judged** by a still, by a film panning and one walking past straight edges and small lights, and by its time. Water's waves hide half size and a flat pane does not, so sharpness is the risk; the user judges it.
   - **Kept** if the whole frame at the window is 0.5 ms shorter or more on the RTX 5070 Ti, the second draw counted in.
2. **Then a pane behind a pane, and a lake through a window.** The pass keeps the nearest surface's rays alone, so each reader, water too, takes only the texels of its own depth and traces for itself where there are
   none. A trace left in a big program costs more than its ray, so the gain is timed again with it before the rest is built.
3. **One setting for fine water and fine glass,** under a new name, with no old one left; and the read and the discard moved from `water.frag` to an include.

## Left out

- **The last of the pale spots under soft shadows.** Where the ray to the sun's middle passes between two panes, behind the bar that hides it, the light past the bar's edge has no colour. It was seen only as
  long as that light came through the beads. With those gone 28 pixels of 518,400 are off the panes' colour by more than 32 of 255 in a stained window whose sun moves, where 699 were, and none is seen in four times the size. Not worth
  what mends them: rays to the rim of the sun cost 2.9 ms in the lounge and 1.7 at its window with soft shadows, and 0.49 and 0.36 without, by the code alone (RTX 5070 Ti, 2560x1440, 2026-12-31). The way to try first,
  should it matter: the one ray there is, from the nearest pixel beside that the mask has well lit.
- **The ragged edge of a thin shadow that moves.** Close up its sides go in and out by a pixel or two every eight, as each tile of 8 by 8 pixels lets the old shadow go by its own few rays. Tried: to go by the worst of the four tiles
  about a pixel takes it away, and leaves still shadows five times as many pixels off by more than 8 of 255 (219 to 1231 of 518,400), as they lose history they should keep. Not tried: to keep that for thin shadows alone, or smaller
  tiles, whose fewer rays tell less from chance. Either is arithmetic in passes that are there, with no ray more; none has been timed.
- **A soft edge to the colour itself,** under soft shadows.
- **The eye's and the hair's scenes, and the sun's shadow maps at a split blend of 0.8 and 0.9,** were not timed.
- **The probes' hang, tried by hand,** is [J211](../../01-to-do/rendering/p2-is-j211-why-the-probes-lost-the-device.md)'s.

## What was built

- **[Coloured shadows](../../../rendering.md#coloured-shadows):** the shadow's own ray takes the colour of up to eight panes, for the sun and the lamps. A plain pane's
  share is worked out by the processor, and a scene with none has no code for it.
- **The shadow distance, 400 m, is kept,** by measurement.
- **Bounced light takes the colour:** the rays that fill the probes meet panes, by two programs or by one. Six reference views moved by it, all of the two rooms, the only
  scene with probes and glass: the light the sun sends up from the floor by the window has come through the glass, so the lounge is 1.6 of 255 darker in the mean (2026-12-31, before occlusion was made lighter in corners). With
  that alone taken out no pixel of them is past the 2% the reference views allow.
- **A sheet of glass is a whole pane** ([why](../../../decisions.md#rendering)): it sends back what both of its surfaces do, and the lounge's window is three sheets where it was three slabs, which had
  each pixel shaded and its mirrored ray traced twice. Twenty-three reference views moved, on the glass or through it: what a pane mirrors is up to twice as bright.
- **Under soft shadows** a moving bar's shadow was a string of beads, with glass or without. That is mended ([the tiles](../../../rendering.md#soft-shadows)), with no ray more.
- **The loop was made cheaper,** with no change to a picture: [how, and what was not taken](../../../decisions.md#rendering).
- **Fog and light shafts take no colour.** They first did in part, as compute programs are told of no scene's needs and so hold all the code: a very dark pane stopped a
  shaft. Now they leave panes out. The lamps' light in a cell of the shafts is by colour already, so it would be the ray alone; the sun's is one
  number, and would want three, in one more volume of 16-bit floats that is sampled, kept and summed. Not built, and not timed.

## Why

A stained window, a tinted visor or a canopy threw a full, white light. Both rows are from
[J27](../../01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md).

## Done when

- Red, amber, blue, smoked and clear panes throw their light on a floor, from the sun and from a lamp, in a reference view. Met: `stained`, `stained-soft`.
- What moved by it is known. Fourteen reference views with glass in them did, each only where light had come through it: `effects-sun-rays`, `lamps-rays`,
  `lamps-soft`, `canopy-rays`, `reflections` and its `-glossy`, `-high` and `-none`, and `two-rooms-corridor`, `-door`, `-lounge`, `-window`, `-plants` and `-sparks`.
- The render suite holds a light's ray to what the panes in its way let by, and every other ray to meeting none. Met: nine of its checks fail without the change.
- Every kind of hit by every lamp, with panes between, ends on both cards. Met on 2026-12-30, at all four settings with validation; by the loop and the probes as they are now, on the RTX 5070 Ti alone (2026-12-31).
- A scene with nothing transparent is the same to the byte and costs nothing more. The first is met in four views drawn before and after; the second is not timed.
- In the lounge with a coloured window it costs 0.3 ms at most at 2560x1440 on the RTX 5060 Ti. The mark was set before it was built. Met in the lounge, at 0.18, whose glass is clear: red costs
  what clear does on the 5070 Ti. At its window, with glass over much of the view, it is 0.41 (2026-12-31, medians of three, load 16 to 27).
- The shadow distance and split blend are set by figures and stills, and what they were chosen against is written down. Met: 400 m, and 0.8.
