---
title: 'Ground in clusters'
description: 'Kilometres of ground, loaded a cluster at a time'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies:
        - p0-ft-j136a-terrain
    references:
        - p6-ep-j136-ground-plants-and-water
        - p2-dl-j154-streaming-a-world-designed
        - p2-ft-j144-groups-placed-as-one
---

Ground of 8 km and more, in clusters of 4 by 4 tiles, each a [piece](../../../streaming-a-world.md#what-a-piece-is)
(required by the user, 2026-12-27).

<!--more-->

[As built](../../../terrain.md#clusters).

- **The cook** makes a far model a cluster (`Geometry::TerrainFarModel`), and the index names it, the cluster's lowest and highest point, and the group beside it if there is one.
- **`Scene::AddTerrain`** makes an entity a cluster with its far model. `Scene::StreamTerrain` (the frame system `terrain.stream`) loads the tiles and the group within 1,250 m of
  the camera that is seen from, a cinematic's too, and lets them go.
- **The renderer** knows a [stand-in](../../../rendering.md#a-stand-in-and-what-it-stands-for): the far model is drawn, or all that is under it once it is all in, and they change places by one dither. What was
  under it is freed at once.
- **`scripts/make-wide-ground.py`** makes the test ground, 8 km square: the sample's hills in the middle, two roads that meet, and six places of interest in the groups of
  their clusters. Nothing of it is committed.

**Decided** ([rendering](../../../decisions.md#rendering)): the distances and the slack; a far model's edge never under the ground; one dither shared by the two; four models a frame that take finer levels.

**Met**, on that ground at a mean of 50 m/s and up to 150 half-way, from edge to edge and along its road ([figures](../../../terrain.md#measured), an RTX 5070 Ti at 1440p but where it says otherwise):

- Every cluster was whole within 0.17 s of being asked for, from a cold disk, where it has 5 s at 50 m/s. The log has no cluster that was not whole by the time it was to be drawn, and the pictures no gap.
- One view drawn by the tiles and by the far model differs by a mean of 0.006% of full scale. Moving the camera by a metre makes 0.55%.
- What is always loaded: 75 pages and 3.5 MB of buffers, some 13 MiB of the 48 allowed (counted on an RTX 5060 Ti). A far model is 0.2 MB of the 256 KiB.
- Memory stays as it is while the camera goes on. A test flies over 8 km by steps of 5 m and holds the clusters loaded to 16, those drawn to 9, and has every entity given back (`scene`). Another
  holds that a model stood in for is freed with its materials once nothing asks for it (`render`).
- The sample's own hills go on as they were.

**Met but for one thing: no frame late.** The clusters' own work took 8.4 ms at most in a frame while under way. But the first plain mesh of a group to be drawn, a house or the tower, made its pipelines there and then, which
took 2.2 s, once a run. Any mesh does so that comes late to a scene, and the start's own pipelines take 0.5 to 0.8 s each. The cure is [J171](p1-ft-j171-pipelines-made-off-the-frame.md).

**Measured since,** on 2026-12-28 on a quiet machine, an RTX 5060 Ti at 1440p, with J171 and every cache empty: no frame of the flight from edge to edge was over 31 ms. The commit before J171 froze for 3.0, 2.4 and 2.2 s in it.

**Not checked in the running game:** a cluster with a missing or a broken tile. The suites hold it, with a model and a group that fail. A collision file that is missing still stops the game as it starts.

**Found on the way:** the far model's skirt was wound the wrong way and showed the sky through it; tiles that the scene's prefetch had asked for, and that were let go before they were drawn, stayed loaded.

**Left out:** the density of a cluster's plants, which comes with the plants ([J136b](../../01-to-do/rendering/p6-ft-j136b-plants-by-the-thousand.md)). No debug view tells a far model from tiles.
