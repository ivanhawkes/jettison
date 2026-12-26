---
title: 'Temporal AA the default, MSAA gone'
description: 'One anti-aliasing path, once pictures agree'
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

J49a's temporal anti-aliasing made the default, then the only one (the user's decision of 2026-11-25), once
its pictures are agreed to be the better.

<!--more-->

## What remains

The default changed and the reference views drawn again; then MSAA, its
resolves, its shader variants and the setting taken out, which is what lets the visibility buffer
([J50](p6-ft-j50-visibility-buffer-and-software-raster.md)) in.

Of the [alpha-tested materials](../../../rendering.md#alpha-tested-materials) it deletes:

- the program `depth_prepass_masked`, without MOTION, and the coverage it writes as its alpha (`depth_prepass.frag`);
- `RenderState::alphaToCoverage`, in `MaterialCache` and `PipelineCache`, `Geometry::AlphaToCoverage`, and its checks in `BrdfTests`;
- the sharpening of the alpha over a pixel (`MaskedCoverageOf`'s width): half of that coverage is the alpha at its cutoff, which is
  all that the prepass at one sample, the cascades, the rays and `mesh.frag`'s glass with holes ask.

## Where it stands

Stopped on 2026-12-26 with the default not changed: every reference view was drawn under temporal anti-aliasing and compared,
and four things are worse than under MSAA in ways J49a did not record.

- **Sparks all but go** (`effects`, `effects-sun-rays`): what moves over a still surface has no motion of its own, so a
  frame's spark is averaged with up to 32 frames without it.
- **The glow of what is small and very bright shrinks** (`ostra-night`, whose sun's glare is about half as wide;
  `polished-hull`, `reflections`): with bloom off the sun's disc is the same size, so it is the bloom that has less to
  spread, most likely because the resolve averages compressed colours.
- **What vanishes leaves its thin lines** for five to seven frames (`interior-opened`), most likely held as thin things
  are, with nothing nearer left in the frame to say they were covered.
- **Specks in a moving shadow** (`elbow`), most likely the same hold.

No other view was seen to be worse: the 32 that differ most were looked at, and the rest measured. The ray check now runs under
temporal anti-aliasing too, which the smoke test needs once it is the default.

## Decided

The user tried it on their own monitor and found it good in all situations (2026-12-26), so the lettering that
softens as the view turns is accepted, and approved the switch.
[J59d](../../03-done/characters/p6-ft-j59d-the-alpha-dither-with-j49.md) found that cut-outs lose nothing by it.

## The cost

GPU milliseconds a frame at 2560 x 1440, the mean of 300 frames, Release, effects by rays, nothing else running
(2026-12-26, the scenes and arguments of
[J49a](../../03-done/geometry-and-ray-tracing/p6-ft-j49a-motion-history-and-temporal-aa.md)'s script):

| Scene | 5060 Ti, MSAA | Temporal | 5070 Ti, MSAA | Temporal |
| --- | --- | --- | --- | --- |
| `kit` | 1.33 | 1.51 | 0.71 | 0.81 |
| `field` | 1.91 | 1.99 | 1.03 | 1.09 |
| `interior` | 3.97 | 4.08 | 2.17 | 2.19 |
| `orbit` | 3.17 | 3.36 | 1.69 | 1.79 |
| `screens` | 1.48 | 1.75 | 0.77 | 0.92 |

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
