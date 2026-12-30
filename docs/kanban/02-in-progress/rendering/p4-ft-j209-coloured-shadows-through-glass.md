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

- **Its cost on the RTX 5060 Ti, by the loop it has now.** The first one took 0.47 ms there in the lounge, against the 0.3 ms set for it, and 0.68 at the window. The
  one built since takes 0.09 and 0.20 on the RTX 5070 Ti, where the first took 0.26 and 0.38. Timed there, the last mark below is met or not.
- **The probes' hang, tried by hand.** What a probe's ray does at a hit has changed, and [any such change may bring the hang back](../../../faults-of-others.md#the-probes-in-two-steps).
  `every-hit` ends on the RTX 5070 Ti, but the hang needs another program beside it. That trial is meant to hang the card, so its user says when.
- **To be timed too:** the eye's and the hair's scenes, and the sun's shadow maps at a split blend of 0.8 and 0.9.
- **The split blend is 0.8 still.** 0.9 is better in rooms and a little worse out of doors ([the figures](../../../rendering.md#sun-shadows)). It moves nearly every
  sunlit reference view that is drawn by maps, so it is the lead's to choose.
- **Left out:** a soft edge to the colour itself, under soft shadows.

## What was built

- **[Coloured shadows](../../../rendering.md#coloured-shadows):** the shadow's own ray takes the colour of up to eight panes, for the sun and the lamps. A plain pane's
  share is worked out by the processor, and a scene with none has no code for it.
- **The shadow distance, 400 m, is kept,** by measurement.
- **Bounced light takes the colour:** the rays that fill the probes meet panes, by two programs or by one. Six reference views moved by it, all of the two rooms, the only
  scene with probes and glass: the light the sun sends up from the floor by the window has come through the glass, so the lounge is 1.6 of 255 darker in the mean (2026-12-31, before occlusion was made lighter in corners). With
  that alone taken out no pixel of them is past the 2% the reference views allow.
- **A sheet of glass is a whole pane** ([why](../../../decisions.md#rendering)): it sends back what both of its surfaces do, and the lounge's window is three sheets where it was three slabs, which had
  each pixel shaded and its mirrored ray traced twice. Twenty-three reference views moved, on the glass or through it: what a pane mirrors is up to twice as bright.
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
- In the lounge with a coloured window it costs 0.3 ms at most at 2560x1440 on the RTX 5060 Ti. The mark was set before it was built. **Not met.**
- The shadow distance and split blend are set by figures and stills, and what they were chosen against is written down. The distance is; the blend waits for a choice.
