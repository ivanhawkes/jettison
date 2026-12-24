---
title: 'Motion, history and temporal AA'
description: 'Motion vectors, a frame history, temporal AA'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j47-sharp-ray-traced-reflections
    references:
        - p6-ep-j49-temporal-foundation-glossy-reflections
---

The first step of J49: what every temporal effect stands on, and the anti-aliasing that uses it.

<!--more-->

## What remains

- The reference views with it off: 27 of the 107 were compared, and are the same to the byte as the tree
  before this drew them (22 the same as their references, five whose references are older than what
  lavapipe draws today, against that tree's own frames). The other 80 have not been looked at.
- **A highlight on moving glass leaves specks** (the `dock-sequence` view with `--antialiasing temporal`, the
  ship's canopy). Glass has no motion of its own, and the likely cause, not proved, is the hold of a thin
  bright thing, which keeps its history unbounded for eight frames. The next step: bound what is
  held, or do not hold where a transparent draw covered the pixel, then measure the struts again.
- A small bright ship moving fast across the stars, which the pictures do not have.
- The motion of a skinned and of a shape-blended mesh, of a planet and of the meshlets' late pass is built,
  and has no rendered test: the box's is what is tested. `view motion` over `figures`, `faces` and `orbit`
  is the look to take, and a test of a skinned one the next step.
- Rebasing over J20 (afd3c13a), and the gate.

Put to [J49d](../../01-to-do/geometry-and-ray-tracing/p6-ft-j49d-temporal-aa-the-default-msaa-gone.md) or
later, since MSAA is the default: what is worse with it, below.

## Why

A mirrored edge crawls and thin struts shimmer as the camera turns: MSAA shades a pixel once, so it
steadies a silhouette and nothing within one. The denoisers of J49b and J49c need the same vectors and
history.

## What was built

[Temporal anti-aliasing](../../../rendering-effects.md#temporal-anti-aliasing): the prepass's motion target, the
HDR image of each frame in flight as the other's history, `temporal-depths` and the resolve; the setting
`render.antialiasing` with its words in four languages, `--antialiasing`, and `view motion`. Eight tests
(`TemporalTests.cpp`), three of them rendered; three reference views (`kit-temporal`,
`screens-temporal`, `post-temporal`).

## What was settled

- **One sample a pixel, not MSAA under it**: the user's decision is that it takes MSAA's place, and
  J50 needs a frame of one sample.
- **Sharp before still**: the history is read by a cubic, texel for texel where nothing moved, and counts for
  12 frames where something did; textures are read half a level finer.
- **A thing no wider than a pixel holds its history** for the eight frames of the jitter, or it flickers. It
  has to be brighter, or darker, than all about it: taking a slope for one cut hard seams into a lamp's
  reflection.
- **What was covered is found from this frame's depths taken back**, not from the last frame's kept: the
  jitter would find every thin thing uncovered.
- **The outlines go before the resolve**, where their edges are smoothed; so they bloom a little.
- **Hair cards are cut at a half** until J59d's dither.
- **MSAA stays the default**: small text and the mirror's edges, below.

## What it does

Measured on lavapipe at 1920 x 1080 over 40 frames with the camera turned 0.001 rad between each: the second
difference in time of a pixel's luma, of 255, its mean and its worst hundredth, which an even movement
leaves near none; and the mean gradient, for sharpness.

| Region | MSAA | Temporal | Gradient |
| --- | --- | --- | --- |
| The kit's struts | 2.31, 45 | 0.90, 14 | 10.3 to 8.8 |
| Small text on a screen (the last three lines) | 5.30, 70 | 1.76, 17 | 39.3 to 30.3 |
| A crate, direct | 2.07, 31 | 1.38, 11 | 8.6 to 7.8 |
| The crate mirrored in the floor | 2.61, 34 | 2.10, 39 | 6.2 to 5.9 |
| A ball mirrored in the floor | 0.21, 1 | 1.41, 26 | 4.1 to 4.0 |

- **Struts and seams** are cured: lines MSAA draws as dashes are whole.
- **A mirrored edge** has no steps in it, and still flickers as the camera turns, the ball's more than under
  MSAA, whose steps stand still where the ball does: the history is found by how the floor moved, not what
  is in it. The reflected thing's own motion, which J49c needs too, is the cure.
- **Text** is as sharp as MSAA's while the view is still, and softer while it turns: 14-pixel lettering, about
  9 pixels on the screen, is hard to read then.
- **Ghosts**: a highlight on the docking ship's canopy leaves a scatter of bright specks behind it as it
  slides over the glass, a fault to put right. None were seen on the glass, particles or outlines of their
  benches with the camera turned 0.01 rad a frame. A small bright ship crossing stars was not captured, nor a
  game's waypoints, which are drawn after it and are not touched.

## Exit criterion

With it off every reference view is the same to the byte (27 looked at, all the same). With it on: a still
scene converges (tested), a moving thing's vector is right to a small part of a pixel (tested: a hundredth
in the arithmetic, a twentieth as drawn, which is what the frame's 8 bits tell), a cut leaves nothing behind
(tested, by another camera and by a jump: the frame after is the same to the byte as one with no history),
and a capture is the same every run (`kit` and `screens`, twice).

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
