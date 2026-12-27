---
title: 'Levels of detail ignore normals'
description: 'Light smeared over flat faces from afar'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p0-ft-j136a-terrain
---

A model's levels of detail are simplified by its shape alone, so a level can be right in shape and wrong in its light.

<!--more-->

## What is known

- Seen on 2026-12-27 on the ground sample's hills: a fold's normal was drawn out down a flat slope in fingers of light metres
  long, at a distance whose error in height was nothing. [Terrain](../../../terrain.md#measured) weighs normals
  since.
- Other models do not: `CookMeshlets` passes clusterlod no attributes but for a terrain's tile, and falls back on its
  sloppy simplifier, which never reads them; `BuildLevels` (`Cook.cpp`), for devices without mesh shaders, calls
  `meshopt_simplify`, which takes none.
- No other model has been seen to show it.

## What remains

- Weigh the normals in both for every model, and compare: the triangles drawn and the frame's time over the dense scenes, and each
  reference frame, by eye where it moves.
- Keep the sloppy fallback where a model needs it to reach its coarsest level, and find what it does to the light there.

**Done when** the terrain's own case is no longer a case apart, or this card says why it stays one.
