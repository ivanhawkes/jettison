---
title: 'Spatial index'
description: 'Phase 6c'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph06-star-systems-and-galaxy
---

Phase 6c, spatial index.

<!--more-->

## Work

Done 2026-11-11. `SpatialIndex` is an octree (`spatial/Octree.h`) over simulation entities as points
in the system frame: sphere and box queries in identifier order, and the count nearest a point
within a limit, by distance then identifier, every structure deciding membership with the same
functions (`spatial/Queries.h`). Its root is a power of two metres across, so every node's bounds
are exact in double; a leaf splits past 64 points and its subtree gathers back at half that; a point
outside the root is held by the root. Looseness is a setting, at 1. A loose octree and a sorted grid
were built and measured against each other (commit `64d5488` has both) and the octree kept (see
[decided](../../../decisions.md)); range results past 512 are radix sorted.

## Exit criterion

Met: the suite runs every query after inserts, steps, jumps across the system, removals with
identifiers reused, a hundred points at one place and points past the root, loose and not, against
brute force, and agrees to the last bit; the measurement is `tests/SpatialBenchmark.cpp`, recorded
under [decided](../../../decisions.md).
