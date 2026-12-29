---
title: 'Clusters come and go in short frames'
description: 'Arrivals, departures and cuts within a budget'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j192-placed-objects-that-cost-nothing-at-rest
        - p6-ft-j136g-ground-in-many-tiles
---

A traveller, and a film's cut, bring ground and groups in and let them go with no long frame. What [J192](../../03-done/rendering/p2-ft-j192-placed-objects-that-cost-nothing-at-rest.md) left.

<!--more-->

## What remains

- **As a cluster goes,** all under it that is an entity is destroyed in one frame, after a walk of every parent in the scene for each of its tiles and groups: some 10 ms at 100,000 objects (roughly), not looked into.
- **A tile's arrival:** its model placed in 4.1 ms, its ray structures 4.8, a plants texture 3.0.
- **Frames of 8 to 10 ms** in which nothing arrives and the render alone is long: why is not known.

## The cut

Built on 2026-12-29: ground is [made ready where a sequence cuts to, or a game says](../../../terrain.md#clusters), and a large group is [read on every core](../../../scene.md#groups) where a frame waits for it. The frame of the cut back in `stress-come` with 50,000 objects, on the RTX 5070 Ti at 1440p, one run each on a machine nearly quiet:

| | Before | After |
| --- | --- | --- |
| The cut back, foreseen | 1,462 ms, groups 1,454 | 15, groups 0 |
| A scene's first frame, not foreseen | 1,514 ms, groups 1,496 | 351, groups 335 |
| The largest cluster of it, 20,000 objects | 1,103 | 239 |
| At a fixed step, as a recording runs: groups at the cut back | 2,075 | 0.3 |

Where the 1.1 s of one cluster went, by a profile: 95 % was the YAML's, two thirds of the whole its parsing (yaml-cpp), a seventh the freeing of its nodes and another the records made of them. Checks, copies and the parting are the other 5 %, and half of what is left now.

- **A fixed step still waits 0.7 s at the cut** for the models of the clusters it placed, as it waits for every load.
- **Not at once drawn near:** the far models give way over `fade_in`'s time after a cut, as before.

## Measured by

The `stress-come` and the crossing of the 8 km ground, as [J192 was](../../03-done/rendering/p2-ft-j192-placed-objects-that-cost-nothing-at-rest.md#measured-by), whose figures are the ones to beat.

**Done when** no frame is over 1 ms longer as a cluster comes in or goes, and the crossing of the 8 km ground takes 5 ms of CPU a frame at the worst, its start and the cut back to it included.
