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

## The cut

Built on 2026-12-29: ground is [made ready where a sequence cuts to, or a game says](../../../terrain.md#clusters), and a large group is [read on every core](../../../scene.md#groups) where a frame waits for it. The frame of the cut back in `stress-come` with 50,000 objects, on the RTX 5070 Ti at 1440p, one run each on a machine nearly quiet:

| | Before | After |
| --- | --- | --- |
| The cut back, foreseen | 1,462 ms, groups 1,454 | 15, groups 0 |
| A scene's first frame, not foreseen | 1,514 ms, groups 1,496 | 351, groups 335 |
| The largest cluster of it, 20,000 objects | 1,103 | 239 |
| At a fixed step, as a recording runs: groups at the cut back | 2,075 | 0.3 |

Where the 1.1 s of one cluster went, by a profile: 95 % was the YAML's, two thirds of the whole its parsing (yaml-cpp), a seventh the freeing of its nodes and another the records made of them. Checks, copies and the parting are the other 5 %, and half of what is left now.

- **A fixed step still waits 0.7 s at the cut** for the models of the clusters it placed, as it waits for every load. Asking for them sooner would save nothing: each frame of such a run waits for all that is loading, so the wait would only move to the frame that asked.
- **A recording is whole at the cut:** of `--record` over the cut back in `stress-come` with 10,000 objects, the last picture before it and the first two after were looked at, and nothing is missing.
- **Not at once drawn near:** the far models give way over `fade_in`'s time after a cut, as before.

## The crossing

Built on 2026-12-29. A tile's model and its ray structures were long because each waited for the queue, and so for the frame the device was drawing. Now [nothing brought in waits](../../../rendering.md#placing-models-and-ray-structures). The frames in which nothing arrives were the frame's own cost: the plants' patches a seventh of the main thread, then the sort of the textures, the measuring of ray structures and names made for shapes each frame. The patches are seen on every core, and the other three are kept from frame to frame.

The 8 km crossed in 40 s, and `stress-come` with 50,000 objects, each after its first two seconds. The RTX 5070 Ti at 1440p, the second of two runs each, on a machine not wholly quiet, so rough:

| CPU a frame, ms | Crossing before | After | Stress before | After |
| --- | --- | --- | --- | --- |
| Median | 4.5 | 3.0 | 4.9 | 3.9 |
| 99th of 100 | 9.0 | 6.3 | 10 | 6.5 |
| Worst | 15 | 12 | 19 | 13 |
| Frames over 5 | 2,297 of 7,196 | 529 of 10,501 | 2,658 of 5,703 | 1,067 of 7,574 |
| Models placed in one frame, at most | 6.8 | 1.5 | 4.3 | 4.1 |
| Ray structures in one frame, at most | 6.5 | 3.3 | 5.8 | 6.3 |

- **As clusters go,** all that left in a frame are let go in one walk of the scene's parents, not one for each tile and group, and 16 models' files at most are let go in a frame.
- **Not built, as not worth its code:** a share a frame of ray structures. Only a cut has over a hundred to make, 144 in 3.3 ms and 185 in 6.3, and it would have to know what will be traced before it is drawn.
- **5 ms at the worst is not reached.** In all but 3 of the 529 frames over it the largest part is the frame's own systems, the render nearly all of them, and in a profile of that nothing left is over some 6 %. Less would come of the frame's work as a whole, not of what arrives. A texture of 1.3 MiB placed is 3 to 6 ms in a few frames.

## Measured by

The `stress-come` and the crossing of the 8 km ground, as [J192 was](../../03-done/rendering/p2-ft-j192-placed-objects-that-cost-nothing-at-rest.md#measured-by), whose figures are the ones to beat.

**Done when** no frame is over 1 ms longer as a cluster comes in or goes, and the crossing of the 8 km ground takes 5 ms of CPU a frame at the worst, its start and the cut back to it included.
