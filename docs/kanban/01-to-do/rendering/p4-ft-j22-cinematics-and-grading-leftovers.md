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
- What made the `depth-of-field` reference view differ from its reference by 3 pixels once, on the
  first full run after it was captured (2026-12-03); it matched in the 19 runs since. It did again on
  2026-12-06, 3 pixels past the fuzz on the first full run after a shader change rebuilt the headless
  tree, and matched in the next three runs, the view alone and the full set: again the first run
  after a build. A third time on 2026-12-06's gate, the first full run after `mesh.frag` changed, 3
  pixels again, then matched in three runs of the view alone, which overwrote that run's frame and diff.
  A fourth on 2026-12-06's gate after J109, which changed only the network code, so again the first
  full run after a rebuild relinked `render_test`, not after a shader change: 3 pixels, within a
  258 by 34 box at (501, 313) of the 960 by 540 frame; the next full gate matched. That run's frame
  and diff are kept in `build/flakes/depth-of-field-2026-12-06-fourth/` of the primary checkout.
  A fifth on the next commit's gate, also network code alone and the first full run after a rebuild:
  its frame is identical to the fourth's to the pixel, so the first run after a rebuild draws one
  particular other frame rather than noise, which points at state a fresh build or a first run
  leaves (a pipeline cache, say) more than at timing. Its frame, diff and log are in
  `build/flakes/depth-of-field-2026-12-06-fifth/`.
  A cold Mesa shader cache is not it: the view run with `MESA_SHADER_CACHE_DISABLE=true` matched
  (2026-12-12). It stays in the gate so the next difference can be caught: keep that run's frame,
  diff and log (`build/clang-headless/frames/`), which the next run overwrites.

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
