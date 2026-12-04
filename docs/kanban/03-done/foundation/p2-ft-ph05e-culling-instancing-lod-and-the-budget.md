---
title: 'Culling, instancing, LOD and the budget'
description: 'Phase 5e'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph05-space-rendering
---

Phase 5e, culling, instancing, LOD and the budget.

<!--more-->

## Work

Done 2026-11-11. Each draw's bounds in render space in double precision (`render/Culling.h`); meshes
and lights outside the frustum or wholly behind a planet's horizon left out, and each cascade's
casters culled exactly for a sphere against the prism its map shadows; the procedural shapes in five
levels of detail with their geometric errors, the coarsest whose error projects under a pixel drawn;
every draw instanced, those sharing a model, a level and a material batched into one and ordered
front to back (`render/DrawBatches.h`), transforms in a per-frame instance buffer. The depth prepass
is built, measured and kept, off (it is where SSAO's normals will come from); the grid is 32 × 18 ×
48, from a light-budget scene of 265 lights (`scripts/make-light-budget-scene.py`); a CPU device
gets RGBA8 rather than BC7 textures. GPU time per declared pass, from timestamps the engine reads
itself and as Tracy GPU zones (`render/vulkan/GpuProfiler.h`); `--benchmark` reports them with the
frame's counts.

## Exit criterion

Phase 5's exit criterion: met (row 5). In `orbit.yaml` twenty racked containers are one draw, the
planet is out of every cascade it cannot shadow (the shadow pass from 15.5 ms to 4.2 ms on
lavapipe), and on hardware the frame is 0.30 ms of GPU time. The render suite checks the frustum,
horizon and caster tests against brute force, the levels' errors against their meshes, and the
batching; a Tracy capture shows a GPU zone per pass.
