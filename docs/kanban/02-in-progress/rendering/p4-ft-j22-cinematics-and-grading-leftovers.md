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

- A camera blend that steers round an object rather than along a line; a rail is drawn to avoid it.
- The grade blend's shortcut (`GradeBlend.cpp`): a scene's grade changed again mid-blend blends from
  the one it was heading to. Each upload of a table also stalls a frame on the queue.
- Depth of field's near field: a blurred surface before the focus spread over a sharp one behind it
  (the `shortcut:` in `assets/shaders/depth_of_field.frag`); a transparent draw blurred by its own
  depth; bloom taken from the blurred frame ([depth of
  field](../../../rendering-effects.md#depth-of-field)).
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
  It stays in
  the
  gate so the next difference can be caught: keep that run's frame, diff and log
  (`build/clang-headless/frames/`), which the next run overwrites.

## What exists

Sequences of shots, fades, letterbox bars and named events
(`source/engine/scene/include/jettison/scene/Sequence.h`); a colour grade as a 3D lookup table
(`render/ColourGrade.h`), blended between two tables for a scene's change of one, with a sequence's
own look mixed over them from a third; a shot's depth of field, an f-number and a focus drawn at
half size in the post chain.

**Feature doc:** [animation and cinematics](../../../animation.md); grading in [transparency,
particles and
post-processing](../../../rendering-effects.md).
