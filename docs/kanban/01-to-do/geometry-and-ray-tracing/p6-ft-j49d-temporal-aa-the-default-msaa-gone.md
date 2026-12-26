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

The default is temporal since 2026-12-26, and every reference view drawn again under it. MSAA is still to go.

The reference views, drawn under temporal anti-aliasing on 2026-12-26, showed four things worse than under MSAA that J49a
had not recorded, and turning the view in every scene two more. Each is mended, with a test that fails without it
([temporal anti-aliasing](../../../rendering-effects.md#temporal-anti-aliasing) has how):

- sparks went thin and faint: they are drawn after the resolve;
- the glare of what is very bright shrank: past a thousand times white it is averaged as light, not as shown. On the
  kit and the polished hull, the sun ten times as bright besides, no more pixels flicker for it;
- what vanished left its thin lines for up to eight frames;
- a thin moving shadow left specks, the soft and the hard alike;
- hair by soft coverage smeared, and a glass's edges trembled, as the view turned;
- outlines trembled as the view turned.

Drawn after the resolve, sparks were like MSAA's to 0.3% of their pixels; marked as this frame's alone in it, the usual
way, to 1%, and the edges they passed over crawled. A large glow shimmered either way, and is averaged.

**What is left**, small, and each in a corner of its view: a line that lies along the pixels
blinks where a glass magnifies it (`transmission`), and rough glass's edges pulse as the view turns; a pane whose
bottom lies in the plane of its deck blinks along it (`lamps`, `blend`); hair is a little softer.

**Sources**: Karis, "High-quality temporal supersampling" (SIGGRAPH 2014), on translucency after the resolve; FSR 2's
reactive mask, the other way; [Yu and Zhao, 2026](https://arxiv.org/abs/2610.15752), whose trained networks smear
particles with no motion of their own as well. Not tried, for coloured trails behind smoke should they come to be seen: k-DOP clipping
([Ikkala et al., 2024](https://trepo.tuni.fi/handle/10024/211898)), which bounds the neighbours along 16 axes or more.

## Decided

The user tried it on their own monitor and found it good in all situations (2026-12-26), so the lettering that
softens as the view turns is accepted, and approved the switch.
[J59d](../../03-done/characters/p6-ft-j59d-the-alpha-dither-with-j49.md) found that cut-outs lose nothing by it.

## The cost

GPU milliseconds at 2560 x 1440, the mean of 300 frames, Release, effects by rays, nothing else running (2026-12-26). The
resolve was 0.33 to 0.36 on the 5060 Ti before the faults were mended, and is some 0.004 more.

| Scene | 5060 Ti, MSAA | Temporal | Its resolve | 5070 Ti, temporal |
| --- | --- | --- | --- | --- |
| `kit` | 1.33 | 1.51 | 0.337 | 0.82 |
| `field` | 1.92 | 2.03 | 0.354 | |
| `interior` | 3.99 | 4.09 | 0.361 | 2.20 |
| `orbit` | 3.17 | 3.40 | 0.363 | 1.80 |
| `screens` | 1.48 | 1.77 | 0.348 | 0.92 |

The new passes cost only a frame that has what they draw, on the 5060 Ti: a fringe's movement 0.056 (`soft-hair`), an
outline's 0.055 (`canopy`) and 0.072 (`post`), and sparks 0.064, of which the copy of the frame they are drawn over is
0.058 (0.031 on the 5070 Ti).

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
