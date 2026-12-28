---
title: 'Navigation meshes'
description: 'People and creatures find their way on foot'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references: null
---

Where a walker may go, worked out from the ground, and the way there.

<!--more-->

## What was built

[Navigation meshes](../../../ai.md#navigation-meshes) and [walking](../../../ai.md#walking) over them.

- **The bake** (`source/tools/navigation`), by Recast, a library the cook calls last of all, once and as it watches: a file a
  terrain's cluster, or one a place, for each walker, again only where its own collision or a neighbour's has changed.
- **The mesh** (`Ai::NavigationMesh`): the nearest place, the way there as corners pulled tight, a surface that costs more, links,
  and cuts round what stands there. None of Recast is in the engine that runs.
- **Walking** (`Ai::Walking`): characters sent over a mesh, or a deck's as it flies, round doors, crates and each other.
- **Seen** by the console's `navigation on`, and in the ground sample by `ramblers on`
  ([walkers](../../../sample-game.md#walkers)).

## What was decided

In [decisions](../../../decisions.md#ai): Recast for the bake alone, what is saved, and who goes first. Besides:

- **A save holds some of it,** which this card said it would not: the destination, the next two corners, the step it looks again, and where
  it last got on. The way itself is never saved.
- **Walkers turn aside by a rule of their own,** not steering's. That is for vehicles in the open, turns some of them up or
  down, and gives each the sphere that holds it, 0.85 m for a person, who then fits no door.
- **`Ai::FindPath` is not used:** over a mesh, where an edge is crossed depends on the way there, so a node has no one place.
- **Recast reads memory it has not written** (its issue 442, still open): it is given cleared memory, and nothing was
  reported, since it has been.
- **Recast sees a solid as hollow,** and one surface laid on another as the greater of the two by number. The baker puts both right.

## What is left

A mesh is loaded whole, as ground's collision is. The corridor and the lounge are a stand-in in the suite
(`source/tools/navigation/tests/Rooms.h`) until [J133a](../../01-to-do/rendering/p4-ft-j133a-two-rooms-to-light-and-dress.md) has its own.

## Done when, met

| Asked | Found |
| --- | --- |
| Twenty walkers cross the corridor and the lounge round the furniture | All there in 17 s of the world, none held up; thirty sent on and on for two minutes made 508 arrivals, none held up |
| A door shut turns them round | By the other door; with both shut they stop, say so once, and go on when one opens |
| The same run gives the same hash on every build | One hash, pinned, in Debug and Release, on one thread and eight, and from saves at four moments on the way. The bake's bytes likewise |
| A step with a hundred walkers is measured | 0.42 ms on one 3900X, characters and all, and 0.59 at its 99th percentile, on ways of some 45 m among 120 walls, against 0.25 for the same hundred standing |

Four of the ground sample's pinned hashes moved, by the names of four components in the save alone: registering the names and
nothing else gives the same four.
