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

- **A cut** to a place whose clusters are not loaded reads and places their groups in its one frame, since whoever cuts there is to get them whole: 300 ms for 10,000 objects. A sequence, which knows its next shot, is to have the clusters of where it cuts to loaded ahead, a share
  a frame as a traveller's are.
- **As a cluster goes,** all under it that is an entity is destroyed in one frame, after a walk of every parent in the scene for each of its tiles and groups: some 10 ms at 100,000 objects (roughly), not looked into.
- **A tile's arrival:** its model placed in 4.1 ms, its ray structures 4.8, a plants texture 3.0.
- **Frames of 8 to 10 ms** in which nothing arrives and the render alone is long: why is not known.

## Measured by

The `stress-come` and the crossing of the 8 km ground, as [J192 was](../../03-done/rendering/p2-ft-j192-placed-objects-that-cost-nothing-at-rest.md#measured-by), whose figures are the ones to beat.

**Done when** no frame is over 1 ms longer as a cluster comes in or goes, and the crossing of the 8 km ground takes 5 ms of CPU a frame at the worst, its start and the cut back to it included.
