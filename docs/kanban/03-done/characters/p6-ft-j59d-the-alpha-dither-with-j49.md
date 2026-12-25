---
title: 'The alpha dither with J49'
description: 'No dither: cut at the cutoff is better'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-26'
    due: null
    dependencies:
        - p2-ft-j59a-alpha-tested-materials
        - p6-ft-j49a-motion-history-and-temporal-aa
    references:
        - p6-ep-j59-hair-cards-and-alpha-tested-materials
---

What takes the place of alpha to coverage for the [alpha-tested materials](../../../rendering.md#alpha-tested-materials)
under [temporal anti-aliasing](../../../rendering-effects.md#temporal-anti-aliasing)
([J59](../../../characters.md#j59-hair-cards-and-alpha-tested-materials)): nothing. They stay cut at the cutoff, with no dither.

<!--more-->

Only what is cut out hard is meant. Hair by soft coverage is blended since
[J59c](p6-ft-j59c-alpha-tested-geometry-for-ray-queries.md).

## Decided

**No dither** (2026-12-26). The jitter already averages the cut's edge as it does a triangle's, and does it better than
MSAA. A dither over the edge makes it worse. One for what is far off would help, but no game has a hard cut-out yet and
Manifest's art standards bar foliage and fences, so it would add grain, two fitted constants and a path through a shader for
test scenes alone.

## What was measured

On the 5060 Ti at 1920 x 1080, against the same view drawn at 7680 x 4320 and averaged down: the root mean square error of
luma, of 255, about the cut-out, standing still.

| | MSAA | Temporal, cut |
| --- | --- | --- |
| Grille, 2.9, 8, 16, 30, 50 m | 8.2, 13.9, 16.0, 17.1, 14.9 | 7.0, 12.1, 12.3, 11.8, 8.9 |
| Hair cards, 2.4, 8, 20, 40 m | 8.9, 12.1, 15.4, 17.6 | 7.1, 8.3, 9.3, 10.3 |
| Grille, 170 m, from five sides, closer cropped | 23.0 | 16.3 |
| Hair cards, 80 m, from five sides, closer cropped | 20.9 | 16.7 |

**Far off both fail**, MSAA the worse: at 170 m the grille is nearly solid, and at 80 m the tuft has lost much of its hair.
A mip's alpha is the mean of what is there, and once it holds no edge the cutoff makes it all or nothing. So the change to
temporal anti-aliasing loses nothing there.

**Turning** by [J49a](../geometry-and-ray-tracing/p6-ft-j49a-motion-history-and-temporal-aa.md)'s method, about the cut-out, so
it moves little on the screen (second difference, its mean and the mean of its worst hundredth; then the gradient):

| | MSAA | Temporal, cut |
| --- | --- | --- |
| Grille, 2.9 m | 0.34, 30; 3.6 | 0.21, 10; 3.0 |
| Grille, 16 m | 0.25, 23; 9.6 | 0.28, 10; 7.2 |
| Grille, 60 m | 0.34, 30; 18.8 | 0.49, 21; 11.5 |
| Hair cards, 2.4 m | 0.42, 41; 3.3 | 0.16, 10; 2.4 |
| Hair cards, 20 m | 0.25, 25; 8.4 | 0.27, 13; 5.5 |
| Hair cards, 60 m | 0.21, 21; 9.5 | 0.21, 8; 6.3 |

The worst hundredth is lower in all six, the mean higher in three, and the picture softer in all.

**The dither was modelled, not drawn:** the sampling of the two test textures in Python, without the resolve's bounds and
hold. Over the sharpened edge it took the error of the cover from 4 to between 8 and 9 of 255 at a texel a pixel.

## What to build if a game's far cut-outs ask for it

In `depth_prepass.frag` alone, where it has both ALPHA_TEST and MOTION, for hard cut-outs; the opaque pass draws at the
prepass's depth, so it follows by itself. A pixel is drawn where a dither's value is under the share

    mix(alpha >= cutoff ? 1 : 0, texel.a, far)

- **`far`** goes from 0 to 1, by the logarithm, as a pixel spans from a 32nd to an 8th of the image: the root of the area its
  coordinates' derivatives make. Not by the mip level, since a streamed texture's first is only the finest loaded.
- **The dither** is `fade_in.glsl`'s value plus the frame's turn times 2^32 over the golden ratio, wrapping; the turn goes in
  `GpuMotions::jitter.w`. Not the jitter's eight phases, which repeat the same values at the same places.
- **In the model**, at 16 texels a pixel, the grille's error goes from 37 to 14 and the hair's from 37 to 13. Standing still, the
  hair's grain changes by 1.6 of 255 a frame, not 0.6.
- **To watch**: the resolve's bounds and hold at low shares, the soft shadows' history, and a frame with no history, which would
  show the bare pattern. A cut-out's far shadow would still fill or empty.

## Built

**Glass with holes cut in it** keeps them. A material with both `MASK` and transmission was drawn whole: under MSAA since
J49a, whose use of the refractive pass's alpha took it from alpha to coverage, and always under temporal anti-aliasing.
`mesh.frag` cuts it out itself. Its edge is hard under MSAA, where before J49a it was smoothed. The test, `Materials: what lets light through is cut out where its alpha is
under the cutoff`, failed in both modes before.

## Exit criterion

It was the hair cards' views under temporal anti-aliasing with their edges stable in motion. Met by the cut: steadier than MSAA's in the
worst of it at every distance measured, not in the mean at every one, and nearer the truth standing still. No view was added.
The 28 reference views with a cut-out, a transmission or temporal anti-aliasing are the same to the byte, and the render suite passes.

Not checked: a pan across the screen, foliage, which no scene has, and the glass on a graphics card, only on lavapipe.
