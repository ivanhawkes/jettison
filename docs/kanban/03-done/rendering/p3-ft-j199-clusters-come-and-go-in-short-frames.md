---
title: 'Clusters come and go in short frames'
description: 'Arrivals, departures and cuts within a budget'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies: null
    references:
        - p2-ft-j192-placed-objects-that-cost-nothing-at-rest
        - p6-ft-j136g-ground-in-many-tiles
---

A traveller, and a film's cut, bring ground and groups in and let them go with no long frame. What [J192](p2-ft-j192-placed-objects-that-cost-nothing-at-rest.md) left.

<!--more-->

## What it came to

Closed on 2026-12-29 **with its bar met but for 3 frames in 1,000**: of the 8 km crossed, 44 frames of 13,890 are over 5 ms of CPU, and the worst is 8.5. In 40 of them the largest part is the frame's own systems, the render nearly all of that.
The start is not within it, its two longest frames being 23 ms each, nor is the arrival of a tile whose model alone takes up to 3.7. No world hash or capture moved. [Where it ended](#the-crossing) says why it was left there.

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

The 8 km crossed in 40 s, and `stress-come` with 50,000 objects, each after its first two seconds. The RTX 5070 Ti at 1440p, one run each, on a quiet machine:

| CPU a frame, ms | Crossing before | After | Stress before | After |
| --- | --- | --- | --- | --- |
| Median | 3.0 | 2.3 | 3.7 | 3.3 |
| 99th of 100 | 6.6 | 4.5 | 6.6 | 5.1 |
| 999th of 1,000 | 8.2 | 5.8 | 9.7 | 7.5 |
| Worst | 13 | 8.5 | 14 | 12 |
| Frames over 5 | 418 of 10,902 | 44 of 13,890 | 427 of 8,166 | 115 of 9,342 |
| Frames over 8 | 13 | 1 | 31 | 6 |
| Models placed in one frame, at most | 3.7 | 3.7 | 3.8 | 3.5 |
| Ray structures in one frame, at most | 5.7 | 2.9 | 5.0 | 3.1 |

- **As clusters go,** all that left in a frame are let go in one walk of the scene's parents, not one for each tile and group, and 16 models' files at most are let go in a frame.
- **Not built, as not worth its code:** a share a frame of ray structures. Only a cut has over a hundred to make, 185 in 3.1 ms, and it would have to know what will be traced before it is drawn.
- **Left there,** since in a profile of the render nothing is over some 6 %: less would come of the frame's work as a whole, not of what arrives. Of what does, a tile's model of 3 ms and a texture of 1.3 MiB, 3 too, are in a few frames each.

## Measured by

The `stress-come` and the crossing of the 8 km ground, as [J192 was](p2-ft-j192-placed-objects-that-cost-nothing-at-rest.md#measured-by), whose figures are the ones to beat.

**It was to be done when** no frame was over 1 ms longer as a cluster came in or went, and the crossing of the 8 km ground took 5 ms of CPU a frame at the worst, its start and the cut back to it included.
