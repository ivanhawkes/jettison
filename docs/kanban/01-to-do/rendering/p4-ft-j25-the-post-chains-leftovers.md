---
title: 'The post chain''s leftovers'
description: 'A pick by the object IDs, and masks over the UI'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

What the post chain still lacks.

<!--more-->

## What remains

- A pick read from the object IDs under the mouse; the physics ray answers it, for the console's `at` too, by which an
  agent asks what is at a pixel: pointed at a lamp or at a scene's crate, neither with a body, it is told what stands behind.
  No game asks for one yet: what a game picks has a body. A game with something drawn and picked without one would set
  what it needs: a readback, a frame or two behind the click, of a multisampled target (a pass that
  reads its sample zero, since a copy cannot), and the draw's entity mapped back to the world's.
- The game UI and the dev tools under a mask. The output pass draws them without the scene's
  stencil; its own stencil is the UI's clip masks. Nothing asks for one yet, and the first screen
  that does sets which marks it reads and how.
- Ambient occlusion's timings on the RTX 5060 Ti are owed, when that card is free: three runs each of the lounge, its plants, the ground sample and its wood, and of
  the corridor and the ground sample with `--no-ray-tracing`, at 2560 x 1440 with `--benchmark 300`: as it is, with `--fine-occlusion` and with
  `--no-ambient-occlusion`. The lounge and its plants were disturbed by other work there on 2026-12-30, and the rest had one good run or none. They go in
  [the table](../../../rendering-effects.md#two-levels-of-ambient-occlusion).

## Done (2026-12-30)

- **Ambient occlusion for less.** Measured on the RTX 5070 Ti at 2560 x 1440, it was 0.44 to 1.65 ms, a tenth to over a third of the frame. Everyday it is now found for one pixel in four and spread by the plane of each pixel's surface, and
  fine, as before, with `--fine-occlusion`, `render.fineOcclusion` or `--best`:
  [the two levels](../../../rendering-effects.md#two-levels-of-ambient-occlusion), with what each costs. Nothing is kept from frame to frame, so nothing can trail.

## Done (2026-12-12)

- **A transparent part of an outlined shape in the outline.** An outlined transparent draw's batch
  carries the outlined bit, and after the opaque surfaces the depth prepass lays its object ID over
  theirs where it is in front of them, furthest first, with no depth or normal, in a rendering of the
  IDs alone (the `object_id` program, `depth_prepass.frag` with `OBJECT_ID`). The outlines pass
  tells a shape's pixels by their IDs, the stencil still skipping the opaque ones. On lavapipe a
  pipeline that kept the normals beside the IDs, by its write mask or its blend, lost the ID writes
  too, hence the rendering of its own. The new `canopy` reference frame holds both styles round a
  glass canopy; the `post`, `effects` and other outline and glass frames are unchanged.

## What exists

The post chain in [transparency, particles and post-processing](../../../rendering-effects.md):
ambient occlusion, bloom, both outline styles from the stencil and the object IDs, depth of field and
the colour grade; the shell's pick by a physics ray (`Application::Pick`).

**Feature doc:** [transparency, particles and post-processing](../../../rendering-effects.md).
