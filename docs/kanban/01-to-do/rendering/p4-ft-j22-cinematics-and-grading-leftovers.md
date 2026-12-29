---
title: 'Cinematics and grading leftovers'
description: 'Camera blends, the grade shortcut, near field'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

What cinematics and grading still lack.

<!--more-->

## What remains

- Depth of field: a transparent draw blurred by its own depth, not the opaque surface's behind it;
  it has no depth of its own to read, so the transparent pass would write one (a target of the
  nearest transparent depth, weighted by cover), a choice of which draws count. Bloom taken from
  the blurred frame: the output pass mixes the blur in after the bloom chain has read the frame, so
  it needs a full-size composite before the chain, a pass the frame does not have now.
- The near field's shortcuts (`depth_of_field.frag`, `post.glsl`'s `DofShown`): its reach is
  found by sixteen probes, so a thin near surface between them does not spread; below a quarter's
  cover the fringe is fainter than its cover and the sharp pixel under it the half-size one. A pass
  of each tile's widest near circle, and a target of its own, if a shot shows either.
- A blend swings round one role's origin (`around`), not round an obstacle's shape, and the blend
  out is a line.

## Marks (set 2026-12-30, before any of it was built)

- At 2560 × 1440 on the RTX 5060 Ti, at the everyday level, while a shot has depth of field: 0.3 ms of the GPU more
  than the frame took before, for what is transparent, the bloom and the near field together.
- A frame with no depth of field is the same to the byte, and nothing of it is recorded.

## Done (2026-12-24)

- **`depth-of-field` 3 pixels off in some runs**, seen six times from 2026-12-03, mostly in the first
  full run after a build. The window was opened at 1920 × 1080 and then asked to become the capture's
  960 × 540, and the X server's resize arrived a frame late when the machine was busy: in 6 of the 97
  views of a run that filled the memory. The scene's models then first drew in a frame 1,080 lines
  high, took a finer level of detail there, and the hysteresis kept it at 540 lines
  ([collecting and culling](../../../rendering.md#collecting-and-culling)).
  Shown by forcing the resize a frame late, which drew the very frame that failed the gates, the same
  to the byte as those kept on 2026-12-06 and 2026-12-24; with the remembered level off, the late resize
  drew the reference.
- **Decided:** the window is opened at the size asked for (`RendererOptions::windowWidth`,
  `windowHeight`), `--window`'s or the smoke test's, so no resize is sent. The hysteresis stays: in
  play it is wanted, and in a capture the other way to it, a load ending on another frame, is closed by
  `ResourceOptions::settleLoads`.
- **References recorded again:** eleven, with the pixels past the fuzz: `orbit`, `orbit-offscreen`,
  `graded` and `saves-de` (1 each), `grade-mix` (64), `post` and `post-rays` (107 each),
  `reflections` (45), `reflections-none` (40), `polished-hull` (13) and `polished-hull-rays` (55).
  They held a level that their first frame, until now always 1,080 lines high, had picked, as
  [J37e](../../03-done/geometry-and-ray-tracing/p2-ft-j37e-levels-of-detail-for-model-files.md)
  recorded of `post`. Each drawn the old way with the remembered level off came out the new
  reference to the byte. The other 94 match as they were.
- **Exit criterion as met:** 24 runs of `depth-of-field`, 12 with a resize asked for late, all the
  reference to the byte, each of their 888 frames 960 × 540 and no swapchain recreated; the same log of
  every frame in 24 views, `--offscreen` and `--ground` among them. The render suite holds a
  renderer's first frame to the size its window was asked to open at.

## Done (2026-12-12)

- **The grade blend's shortcut.** A grade changed again mid-blend blends on from what was shown:
  `GradeBlend` keeps a copy of the tables it shows, bakes the two being mixed into one table at the
  finer size (exact on one grid), and uploads it as "from" at strength 1. The render suite checks it
  at three probes and half way through the next blend.
- **No stall on a table's upload.** A grade table is staged and copied in by the next frame's
  command buffer; the tables replaced and the staging buffers wait out the frames in flight; the
  output pass has a descriptor set a frame in flight. The `graded` and `grade-mix` frames are
  unchanged, validation clean.
- **Depth of field's near field.** A nearer surface whose circle is wider spreads its blur over the
  pixel beyond the pixel's own circle, its cover in the target's alpha (`DofSpreads`,
  `DofNearCover`, `DofShown`). The render suite holds an edge's cover to a disc's blur of it; the
  new `depth-of-field-near` reference frame (the test content's near sequence over the post bench)
  shows the top crate's blur past its silhouette, which was cut at its edge before.
- **A blend that steers round an object.** A shot may name a role its blend in swings round
  (`around`), the camera's distance from it going from one end's to the other's, so it never comes
  nearer than the nearer end. Opt-in, recorded in [decisions](../../../decisions.md#animation-and-cinematics).
  The scene suite flies one from one side of a pad to the other.

## What exists

Sequences of shots, fades, letterbox bars and named events
(`source/engine/scene/include/jettison/scene/Sequence.h`), a shot's blend in on a line or round a
role; a colour grade as a 3D lookup table (`render/ColourGrade.h`), blended between two tables for
a scene's change of one, a change mid-blend from the two baked into one, with a sequence's own look
mixed over them from a third, each table copied in by a frame; a shot's depth of field, an f-number
and a focus drawn at half size in the post chain, with its near field.

**Feature doc:** [animation and cinematics](../../../animation.md); grading and depth of field in
[transparency, particles and post-processing](../../../rendering-effects.md).
