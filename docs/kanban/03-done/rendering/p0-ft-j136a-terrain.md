---
title: 'Terrain'
description: 'Hills drawn, stood on and driven on'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references:
        - p6-ep-j136-ground-plants-and-water
        - p3-ft-j161-ground-that-steering-does-not-go-round
        - p3-ft-j152-wheeled-vehicles
---

Ground made from a height map: hills in the ground sample, drawn, walked and driven on.

<!--more-->

The first step of the [terrain design](../../../terrain.md): [what is built, its files and what it
measured](../../../terrain.md#what-is-built). It has no new shader and no new pass.

- **The cook** reads `terrain/<name>.terrain.yaml` and a 16-bit PNG a cluster into one field, refuses two clusters
  that differ where they meet, and cuts from the field a model a tile, a collision file a cluster and an index. Each
  has a key of its own.
- **Physics** has a [height field](../../../physics.md#height-fields) as a kind of shape.
- **The scene** draws a terrain's tiles by `Scene::AddTerrain`.
- **The [ground sample](../../../sample-game.md#the-hills)** has 512 m of hills round its proving ground, one tile a
  cluster, their heights made by `scripts/make-ground-heights.py`.

**Decided** ([physics](../../../decisions.md#physics), [rendering](../../../decisions.md#rendering)):

- A tile's error is a bound at every point, held by measuring, since the simplifier's own strayed 23 cm where 2 were
  asked.
- No edge of a height field pushes. As Jolt has them, a crate sliding over the join of two was thrown 19 cm up.
- The index is a definition, so a server reads it and a mod patches it.

**Met:**

- The rover drives over the hill, the rolling ground, the dip, the rough stretch and the bank, and across the joins,
  its wheels down for 98% of the way and 18 mm at most from the ground that is drawn (`sample-ground`).
- A crate slides over a join at 7 m/s and rises by nothing (`physics`).
- Two tiles meet with no gap at every pair of levels and of meshlet cuts (`geometry`).
- A change inside a tile cooks that tile and its cluster's collision alone; beside an edge, the neighbour too (`cook`).
- Debug and release builds cook the same bytes, and give a drive over the hills and a scatter of crates over a join
  the same pinned state hashes, saved and loaded on the way.
- Triangles and megabytes a tile at 1, 2 and 5 cm are [measured](../../../terrain.md#measured).

**Left:** the time a frame takes over the hills, and the cook's a tile, are to be taken on a quiet machine. Collision
takes over twice the memory the design had reckoned, for a finer error and the definition kept beside the shape;
[J162](../../01-to-do/simulation/p3-ft-j162-ground-held-by-keepers.md) can let that go. The cook decodes every
image each time it runs.
