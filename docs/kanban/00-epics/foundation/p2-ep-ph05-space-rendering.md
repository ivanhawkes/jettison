---
title: 'Space rendering'
description: 'Phase 5, in its sub-phases'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph00-the-first-plan-phases-0-to-13
---

Phase 5, space rendering.

<!--more-->

## Work

Done 2026-11-11. Sub-phases 5a–5e; catalogue entries 19 and 20, and the shader plan before entry 19.

## Exit criterion

The sample scene is a lit, shadowed station over a planet, its floodlights and beacons point and
spot lights assigned to clusters, drawn within a frame budget measured on lavapipe and on hardware.
The lights-per-cluster debug view shows the assignment. Met: `orbit.yaml`, measured by `--benchmark`
(see [architecture](../../../rendering.md#measuring-the-frame)): 0.30 ms of GPU time a frame on an
RTX 5060 Ti at 1248 × 1358, against a budget of 4 ms, and 33 ms on lavapipe at 640 × 480, against 50
ms; with 265 lights on the station, 0.47 ms and 46 ms. F3 shows the assignment, which the smoke test
checks every frame.

## Cards

- [x] [Textures, materials and geometry](../../03-done/foundation/p2-ft-ph05a-textures-materials-and-geometry.md)
- [x] [PBR, image-based lighting and the sky](../../03-done/foundation/p2-ft-ph05b-pbr-image-based-lighting-and-the-sky.md)
- [x] [Clustered lights](../../03-done/foundation/p2-ft-ph05c-clustered-lights.md)
- [x] [Sun shadows](../../03-done/foundation/p2-ft-ph05d-sun-shadows.md)
- [x] [Culling, instancing, LOD and the budget](../../03-done/foundation/p2-ft-ph05e-culling-instancing-lod-and-the-budget.md)
