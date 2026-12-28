---
title: 'Ground held by keepers'
description: 'Collision that comes and goes by saved state'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies:
        - p6-ft-j136g-ground-in-many-tiles
    references:
        - p2-dl-j154-streaming-a-world-designed
        - p1-ft-j160-authored-things-known-by-name
        - p2-ft-j144-groups-placed-as-one
---

Collision of a large world held a cluster at a time, where something needs it.

<!--more-->

## What was built

[Pieces and keepers](../../../physics.md#keepers), [ground's meshes by parts](../../../ai.md#navigation-meshes), and the ground
sample on both ([the hills](../../../sample-game.md)).

- **Pieces** (`Physics::Piece`, `PhysicsWorld::DefinePiece`): a static shape known by its name and its box, read by a reader of the
  simulation's own, ahead of who comes, and let go. A step whose file is late waits for it.
- **Keepers** (`Physics::Keeper`): an entity with a near and a far distance. Whether a piece is held is saved and hashed.
- **Bodies put by** (`Physics::Stopped`) where the ground is not held: still, solid, and given their velocity back with it.
- **Navigation by parts** (`Ai::NavigationPart`): a mesh holds the clusters its ground does.
- **Edited ground** (`Physics::PieceWatch`): a development build reads a cluster again when its collision or its navigation
  changes, and the world says that its run cannot be replayed.

## What was decided

In [decisions](../../../decisions.md): [what leaves held ground stands still](../../../decisions.md#physics), in place of being taken out of
physics, as the design had it; and [ground not held is taken to be open](../../../decisions.md#ai) by a walker's way.

## What is left

- **A wall in ground not held** is found once that is held. Knowing it sooner takes a table for each cluster of what it costs to
  cross from edge to edge, always loaded: a file format, a stage of the cook and a second search. A world of long cliffs or
  rivers would want it; on the sample's hills the worst of 10,000 ways is 16% longer without.
- **No ground of 16 km has been cooked.** What was measured at that size is the 64 clusters of the 8 km ground, four times over.

## Done when, met

| Asked | Found |
| --- | --- |
| 16 km square holds 25 MB of collision for one group at most | 18.3 MB: four clusters of 4.6 at most, for one keeper or four together, at up to 300 m/s. Up to 15 more for a moment as files are read, and at 300 m/s as many as eight in memory |
| Slow files and fast give the same hash after every step | They do, in physics' suite, with a delay on each file, reading ahead and not |
| A save at a cluster's edge loads the same | It does, there and for walkers on their way over the edge, and in the sample with a cluster let go |

**The 8 km ground crossed** on the slant from near a corner, 9 km at 150 m/s in step with the clock, in Release on a 3900X that other
work shared:

| | By a keeper | Held whole |
| --- | --- | --- |
| Memory, physics' own 10 MB included | 50 MB at most | 303 MB |
| First step | 80 to 91 ms | 462 to 695 ms |
| Steps that waited for a file | None, nor with each file 200 ms slower, nor at 50, 300 or 600 m/s | None |
| Worst step in which ground came or went | 0.28 ms | |
| Worst step of all | 1.3 to 3.3 ms | 0.5 to 4.4 ms |

The worst of all are steps in which no ground came or went, with either, so they are taken to be the machine's other work.

**Four of the ground sample's pinned hashes moved,** as the ground's saved state is now other bytes. Every transform at every step of the
sample's suite, 72,968 steps, was compared before and after. The four pinned worlds are the same at all their 5,491 steps. With all the
ground held, 3,974 of the 3,975 runs are the same throughout; the other drives round a small planet, in a frame where nobody keeps
the hills. With the sample's distances the only others to differ put the rover a kilometre off, where what lies at the start is put by.
