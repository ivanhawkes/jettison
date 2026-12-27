---
title: 'Terrain'
description: 'Hills drawn, stood on and driven on'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ep-j136-ground-plants-and-water
        - p3-ft-j161-ground-that-steering-does-not-go-round
        - p3-ft-j152-wheeled-vehicles
---

Ground made from a height map: hills in the ground sample, drawn, walked and driven on.

<!--more-->

The first step of the [terrain design](../../../terrain.md), and worth having alone. It takes no new shader. Some of
it is there so that clusters, roads and painting can come later without doing it again ([the
choices](../../../terrain.md#choices-to-make-now)).

## What exists

Models with [meshlets](../../../rendering.md#the-meshlet-page-file), levels and ray structures; the cook, whose image
reader takes 16 bits; the sample's proving ground, with its grid in metres and its daylight. Jolt has a height field,
and [our shapes](../../../physics.md#shapes-from-data) do not.

## What remains

- **A terrain file** the cook reads: lowest and highest, metres a sample, squares a tile (256), tiles a cluster (4 by
  4), the simplifier's error, and the material's name.
- **Heights, a file a cluster:** a PNG of 16 bits named by row and column, which may be below nought so that a world
  can grow any way. Two neighbours both hold the samples on their shared edge, and the cook refuses a pair that
  differ, naming both.
- **The cook works on the whole field, then cuts it,** so that a road can later change the heights before anything is
  made from them. It never writes to the source.
- **A tile as a model,** named by its row and column, its place measured from its own corner: cut along Jolt's own
  diagonal, its normals from the whole field, its edge vertices locked at every level. A vertex that is kept stays on
  its sample. It has no texture coordinates and no tangents.
- **A key a tile,** from its own samples, those round them and its settings, so that one stroke cooks one tile again.
- **An index** beside the tiles: where the terrain starts, its spacing, its clusters and their tiles.
- **A height field** as a kind of shape, one a cluster, in the [collision
  file](../../../physics.md#a-models-collision-shape), from the same samples.
- **The sample's ground:** 512 m square at a sample a metre, with a hill, a bank, a dip and a rough stretch round the
  proving ground, which stays level. It sets one tile a cluster, so that it has a join of both kinds to cross.
- **Steering** leaves the ground out
  ([J161](../../03-done/simulation/p3-ft-j161-ground-that-steering-does-not-go-round.md)).
- **Measured:** triangles and megabytes a tile at 1, 2 and 5 cm.

All of it is loaded, which does for 4 km. An edit shows as it is cooked; its collision waits for the world to start
again. The sample's world changes, so its pinned hash moves.

**Done when** the rover drives over the hills and across a join with its wheels on the ground that is drawn, a crate
slides over a join without a bump, no gap shows between tiles at any level, a change inside one tile cooks that tile
alone, and the steps are the same to the bit across builds.
