---
title: 'Decals'
description: 'Markings, scorches and grime laid on surfaces'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies: null
    references:
        - p4-ep-j133-decorated-station-interiors
        - p2-ft-j133c-light-shapes-profiles-patterns
---

Markings, scorches, leaks and grime laid over whatever surfaces they fall on.

<!--more-->

## Why now

They were out of [scope](../../../scope.md#rendering) for one reason, that no game needed them, and not for a fault in
them. The user wants them (2026-12-27). Nothing in the renderer stands in the way: clustered forward shading suits
them, as they are listed by cluster as the lights are, and the [bindless
table](../../../rendering.md#materials-and-programs) holds their textures.

A model's own markings stay in its mesh, by its `decal` [coordinate
set](../../../rendering.md#texture-coordinate-sets). This is for what crosses kit pieces, differs from one copy of a
model to the next, or is put down in play.

## The design

- **As authored**, a decal is an entity with a `decal` record: its transform's box, a library material of the program
  `mesh`, an order and how often the picture repeats. It hangs from what it is on.
- **Its order** is the record's number, then which was laid later, sorted on the CPU, so that a frame is the same
  every run.
- **The clusters** have a list each, made as the lights' is and by the same rule for one that does not fit.
- **The texture's level** comes from the plane of the surface at the pixel, worked out and not read from the pixels
  beside it, so a box's edge has no line round it.
- **What refuses them:** a material by its `decals` parameter, and any surface more than 75° from the box's axis.
- **The pool** has a most, 256 by default. Past it the oldest fades over three seconds.
- **What a ray hits** shows them, settled by measuring: below.

## What was built

[Decals](../../../rendering.md#decals) has how it works, what it costs and its limits.

- `DecalComponent` and its scene record, `Scene::LayDecal` for what is put down in play, and the console's `decal`.
- `decals.glsl`, `decal_marks.glsl` and `cluster_decals.comp`, and the renderer's part in `RendererDecals.cpp`. The code
  is compiled into the surfaces' shaders at a scene's first decal.
- `scripts/make-decal-textures.py`, which draws the three pictures, and the scene `decals.yaml` with its sequence.
- `scripts/make-decal-benchmark.py`, which writes the scenes that are timed.

**What a ray hits.** Walking all of a hundred at every hit cost 1.6 ms at 1440p on an RTX 5070 Ti, in a mirror as large
as the view. Found by slabs across each axis they cost 0.22 ms, so mirrors show them at every level. Probes are filled by
the same rays, so what bounces off a decal is by its colour, as it was when they were filled.

**Done when, as met.** The `decals` reference view has the stripe over the corridor's decks, the number on the door
that slides and the scorch over the corner. Fourteen reference views without a decal came out as they were before, and
`kit` and `interior` took the same time, to a hundredth of a millisecond, as in a build without decals. A hundred in view cost 0.20 ms on an RTX 5070 Ti
and 0.38 ms on an RTX 5060 Ti at 1440p, roughly, as other work was running.

**Left out:**

- **Ambient occlusion** does not see a decal's relief.
- **Lines on a road's crossing** can now be laid, and no scene has any yet.
