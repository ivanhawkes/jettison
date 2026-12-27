---
title: 'Navigation meshes'
description: 'People and creatures find their way on foot'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Where a walker may go, worked out from the ground, and the way there.

<!--more-->

## What exists

A* over [graphs a game gives](../../../ai.md#pathfinding), courses round spheres, steering that avoids, and a
[character](../../../physics.md) that walks. A walker has nothing to tell it where the floor is.

## What remains

- **The mesh** from the collision shapes, for a walker's height, breadth, step and slope, cooked with them. Recast is
  the usual tool (zlib licence); to read first, with whether its answer is the same on every build.
- **A way** over it as a line of corners, pulled tight, taken by the steering there is.
- **On things that move:** a deck has its mesh in its own [frame](../../../glossary.md#frame-coordinates), so a ship's
  crew walk as it flies.
- **What changes:** a door shut or a crate put down closes a part, without the mesh being made again.
- **Links** for a ladder, a lift or a jump.
- **The simulation's**, so the same world gives the same way on every machine, and a save holds none of it.
- **A mesh for each piece** of a [world in pieces](../../../streaming-a-world.md#what-a-piece-is), joined to its
  neighbours at the edges, so that one can come and go without the rest being made again. On ground that is a cluster,
  where a [road](../../03-done/rendering/p6-ft-j136m-roads-along-a-curve.md) may be made cheaper to walk.
- **To be seen** in the debug draw.

**Done when** twenty walkers cross the corridor and the lounge round the furniture, a door shut turns them round, the
same run gives the same hash on every build, and a step with a hundred walkers is measured.
