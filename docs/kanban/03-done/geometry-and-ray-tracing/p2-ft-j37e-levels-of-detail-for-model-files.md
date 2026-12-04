---
title: 'Levels of detail for model files'
description: 'J37''s last sub-phase, which completes it'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references:
        - p6-ep-j37-geometry-the-cook-and-levels-of-detail
---

Levels of detail for model files, J37's last sub-phase, which completes J37 (the geometry module,
the cook, and levels of detail for model files.

<!--more-->

[J37a](p2-ft-j37a-the-geometry-module-and-cooked-glb.md) to J37e): `SelectLod` keeps the level a
draw took last frame while its error covers no more than `kLodHysteresis` (1.25) times the threshold
and the next coarser level's more than the threshold over it, remembered per mesh entity and
forgotten with a replaced scene, one rule for procedural shapes and model files; `SetLodThreshold`
and `GetLodThreshold` on `IRenderer`, a value that is not positive and finite refused, and the
console command `lod_threshold [pixels]` (a command, as the renderer's other settings are, not a
bound variable). Exit criterion as met: render's suite reads the cooked asteroid and finds levels 1,
3 and 4 at 88, 165 and 400 m, a flight in and out at 1% a frame changing level one step at a time
once each way, and a sway of ±2% at a switch distance keeping its level; three reference views,
`asteroid-near`, `-mid` and `-far`, of `scene/asteroid.yaml`; six views re-recorded for the
hysteresis (`post` 106 pixels, its 0.8 m sphere keeping the level its first frame at 1,080 lines
chose; `dock-sequence` 4; `orbit`, `orbit-offscreen`, `graded` and `saves-de` 1 each), each matching
its old frame with the remembered level off ([collecting and
culling](../../../rendering.md#collecting-and-culling))
