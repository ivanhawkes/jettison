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

The first step of the [terrain design](../../../terrain.md), and worth having alone: the sample's floor is flat and
plain, so nobody can judge how a rover moves on it. It takes no new shader.

## What exists

Models with [meshlets](../../../rendering.md#the-meshlet-page-file), levels and ray structures; the cook, whose image
reader takes 16 bits; `mesh_triplanar`, which lays a texture out in metres. Jolt has a height field, and [our
shapes](../../../physics.md#shapes-from-data) do not.

## What remains

- **A terrain file** the cook reads: a height map as a PNG of 16 bits, its lowest and highest, metres a sample and
  squares a tile.
- **A tile as a model:** cut along Jolt's own diagonal, simplified by 2 cm at most, its normals from the whole field
  and its edge vertices locked at every level.
- **A height field** as a kind of shape, and in the [collision file](../../../physics.md#a-models-collision-shape),
  from the same samples.
- **The sample's ground:** 512 m square at a sample a metre, in four tiles, with a hill, a bank, a dip and a rough
  stretch. It stays level where the pad and the steps are. The grid is laid over it.
- **Steering** leaves the ground out ([J161](../../03-done/simulation/p3-ft-j161-ground-that-steering-does-not-go-round.md)).
- **Measured:** triangles and megabytes a tile at 1, 2 and 5 cm.

The sample's world changes, so its pinned hash moves.

**Done when** the rover drives over the hills and across a join with its wheels on the ground that is drawn, a crate
slides over a join without a bump, no gap shows between tiles at any level, and the steps are the same to the bit
across builds.
