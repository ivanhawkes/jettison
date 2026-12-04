---
title: 'Clustered lights'
description: 'Phase 5c'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph05-space-rendering
---

Phase 5c, clustered lights.

<!--more-->

## Work

Done 2026-11-11. `LightComponent` is a point or a spot with a range and, for a spot,
`KHR_lights_punctual`'s inner and outer cone angles; the falloff is inverse square windowed to zero
at the range, and a scene that leaves a range out is refused, while the one-light limit is gone. The
grid (16 × 9 × 24, exponential slices from the near plane to a 2 km cluster range) is one
GLM-compatible file, `clusters.glsl`, which the first compute programs (`cluster_bounds`, kept
between frames until the projection changes, and `cluster_lights`, one invocation per cluster
reserving its share of one index list by atomic add), the lighting include and the CPU reference in
`render/Clusters.h` all compile. The pass list gains transfer passes, to zero the list's allocator
and copy the grid out for the check. The frame UBO's light-list stand-in is retired. F3 shows the
lights-per-cluster heat map, and F2 each light's reach.

## Exit criterion

Met: `orbit.yaml`'s station carries four hull floodlights, two dock lights, a beacon light, two
navigation lights and two work lights, and the floodlights visibly light the hub through its
clusters; the heat map shows them assigned. The headless render test reads every frame's assignment
back and compares it with the CPU reference (21 to 24 frames a scene on lavapipe, none disagreeing),
and fails the run on a disagreement, as it did with an assignment broken on purpose; the render
suite checks the reference's bounds against the projection and its light tests against brute-force
sampling.
