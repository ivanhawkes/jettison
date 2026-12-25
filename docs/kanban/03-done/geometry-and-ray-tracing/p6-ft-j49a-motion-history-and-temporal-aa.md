---
title: 'Motion, history and temporal AA'
description: 'Motion vectors, a frame history, temporal AA'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-25'
    due: null
    dependencies:
        - p6-ft-j47-sharp-ray-traced-reflections
    references:
        - p6-ep-j49-temporal-foundation-glossy-reflections
---

The first step of J49: what every temporal effect stands on, and the anti-aliasing that uses it.

<!--more-->

## Why

A mirrored edge crawls and thin struts shimmer as the camera turns: MSAA shades a pixel once, so it
steadies a silhouette and nothing within one. The denoisers of J49b and J49c need the same vectors and
history.

## What was built

[Temporal anti-aliasing](../../../rendering-effects.md#temporal-anti-aliasing): the prepass's motion target, the
HDR image of each frame in flight as the other's history, `temporal-depths` and the resolve; the setting
`render.antialiasing` with its words in four languages, `--antialiasing`, and `view motion`. Ten tests
(`TemporalTests.cpp`), four of them rendered; three reference views (`kit-temporal`,
`screens-temporal`, `post-temporal`).

## What was settled

- **One sample a pixel, not MSAA under it**: the user's decision is that it takes MSAA's place, and
  J50 needs a frame of one sample.
- **Sharp before still**: the history is read by a cubic, texel for texel where nothing moved, and counts for
  12 frames where something did; textures are read half a level finer.
- **A thing no wider than a pixel holds its history** for the eight frames of the jitter, or it flickers. It
  has to be brighter, or darker, than all about it: taking a slope for one cut hard seams into a lamp's
  reflection. It has to move with what is round it, and not to be light laid over that.
- **What a mirror shows is followed by where its image stands**, by the mirror equation from how far the ray
  went and how the surface turns, in the frame's alpha, which nothing else read: no new target, and no
  search. An edge of the mirror itself goes with the mirror.
- **What was covered is found from this frame's depths taken back**, not from the last frame's kept: the
  jitter would find every thin thing uncovered.
- **The outlines go before the resolve**, where their edges are smoothed; so they bloom a little.
- **Hair cards are cut at a half**, which [J59d](../characters/p6-ft-j59d-the-alpha-dither-with-j49.md) kept.
- **MSAA stays the default**: small text, below.

## What it does

Measured on lavapipe at 1920 x 1080 over 40 frames (the hull's 24) with the camera turned 0.001 rad between
each: the second difference in time of a pixel's luma, of 255, its mean and its worst hundredth, which an even
movement leaves near none; and the mean gradient, for sharpness.

| Region | MSAA | Temporal | Gradient |
| --- | --- | --- | --- |
| The kit's struts | 2.31, 45 | 0.90, 14 | 10.3 to 8.8 |
| Small text on a screen (the last three lines) | 5.30, 70 | 1.75, 18 | 39.3 to 30.1 |
| A crate, direct | 2.07, 31 | 1.15, 8 | 8.6 to 7.8 |
| The crate mirrored in the floor | 2.61, 34 | 1.07, 18 | 6.2 to 6.0 |
| A ball mirrored in the floor | 0.21, 1 | 0.30, 3 | 4.1 to 4.1 |
| The whole of that view | 0.32, 1 | 0.29, 2 | 0.82 to 0.78 |
| A polished hull beside the station | 0.99, 26 | 0.49, 9 | 3.4 to 2.8 |

- **Struts and seams** are cured: lines MSAA draws as dashes are whole.
- **A mirrored edge** has no steps in it and moves as what is mirrored does. The ball, whose image all but stands
  still in that view, is the one thing a little less still than under MSAA: its edge ripples by 1.4 of 255
  where MSAA's steps stand and then jump by 138.
- **Text** is as sharp as MSAA's while the view is still, and softer while it turns: 14-pixel lettering, about
  9 pixels on the screen, is hard to read then. It is what stands against making this the default
  ([J49d](../../01-to-do/geometry-and-ray-tracing/p6-ft-j49d-temporal-aa-the-default-msaa-gone.md)).
- **Specks**, two faults of the first build, are gone: a glint sliding over a canopy, and the lamps of a landing
  field, thinner than a pixel, before a sky that moves apart from them. Both were held as thin things are,
  where the movement was not their own.
- **A game's marks and UI** are drawn after it: the pixels of a document over the scene are the same in both.
- **Motion** of the skinned figures, a face's shape, a planet and the meshlets of an asteroid field: the last
  frame taken by `view motion` to this one is nearest it at the motion's own length (the least error of nine
  lengths tried, the figures' the same at 0.9 and 1).

## Exit criterion

With it off every reference view there was, 107, is the same: 84 to the pixel as their references, and the 23
whose references are older than what lavapipe draws today to the byte as the tree before this draws them.
With it on: a still scene converges (tested), a moving thing's vector is right to a small part of a pixel
(tested: a hundredth in the arithmetic, a twentieth as drawn, which is what the frame's 8 bits tell), a cut
leaves nothing behind (tested, by another camera and by a jump: the frame after is the same to the byte as one
with no history), nor does a thing thinner than a pixel that moves fast (tested), and a capture is the same
every run (the three reference views, twice). Drawn on both cards with nothing from the validation layer.

Not done: its cost is not measured, a thing that moves past a still mirror is not followed in it, and there is
no rendered test of a skinned mesh's motion, only the check above.

**To measure** its cost, in Release with nothing else running, as the [benchmark](../../../build-and-gates.md#benchmark)
says; the passes to look at are `depth-prepass`, `opaque`, `temporal-depths` and `temporal-resolve`:

```bash
cmake --preset clang-release && cmake --build --preset clang-release
scenes=build/clang-release/source/test/content/scene
for gpu in 5060 5070; do for scene in kit field interior orbit screens; do for by in msaa temporal; do
    echo "== $gpu $scene $by"
    build/clang-release/source/test/render_test --offscreen --gpu $gpu --window 1920x1080 --scene $scenes/$scene.yaml \
        --antialiasing $by --benchmark 300
done; done; done
```

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
