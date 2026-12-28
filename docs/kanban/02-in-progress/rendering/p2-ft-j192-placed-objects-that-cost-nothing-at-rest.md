---
title: 'Placed objects that cost nothing at rest'
description: 'Tens of thousands, loaded off the main thread'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136g-ground-in-many-tiles
    references:
        - p2-ft-j144-groups-placed-as-one
        - p6-ft-j136d-far-stand-ins-for-plants
        - p1-ft-j171-pipelines-made-off-the-frame
---

The crates, lamps, walls and rocks of a level: tens of thousands loaded about the camera, that hold no frame up as they come and cost
nothing while they stand.

<!--more-->

The user's, 2026-12-28: a real level has "perhaps 10s of thousands or more of them, that will add up". Today `Scene::AddGroup` reads and makes a
cluster's [group](../../../scene.md#groups) on the thread that asks, and each object is an entity that a frame walks, places, culls, batches
and uploads, moved or not.

## What remains

- **Off the main thread:** the group's file read, parsed and checked on a reader, with all that is worked out from it. The registry is the
  main thread's, so only what it must hold is made there, a share a frame, and the group is shown once it is whole.
- **At rest, nothing:** a frame in which nothing of a still object changes costs the main thread nothing for it.
- **As now:** a broken file is logged and the far model stays; a group is read again as its file changes; who needs a group whole at once gets it
  (`LoadScene`, tests, a sequence's cut); and one let go while it is read, or asked for again, is right.
- **Whatever else a cluster's arrival does at once** on the main thread, where it is 10 microseconds a frame or more.

## Measured by

Levels of 10,000, 50,000 and 100,000 objects of 100 models in the clusters loaded about the camera, 40 in a hundred of them in one cluster:
what they cost at rest, the worst frame as the dense cluster comes and as it goes, and how long it takes to come.

**Done when** 50,000 at rest take under 0.1 ms of the main thread a frame, no frame is over 1 ms longer as a cluster comes in or goes, both by those
levels, and every capture and world hash is as it was.
