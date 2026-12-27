---
title: 'Ground held by keepers'
description: 'Collision that comes and goes by saved state'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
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

All of it held is 420 MB at 8 km and 1.7 GB at 16, on a server too, a third of it definitions. The rules are
[designed](../../../streaming-a-world.md#the-simulation): by the keepers' own state, never a camera, and saved.

## What remains

- **Keepers:** an entity marked with a near and a far distance. A piece is held from one to the other, and whether it
  is held is saved and hashed.
- **Shapes asked for by name,** made beside the step, and let go. Today one is defined once, at the start.
- **A reader** for the simulation alone, which works ahead of a keeper. A step whose file is late reads it and waits.
- **Bodies put by** where the ground is not held; a crate stops at the edge.
- **In a development build,** a cluster whose file changed is held anew, so that edited ground can be stood on without
  a restart. The run is marked as one that cannot be replayed.

**Done when** a world 16 km square holds 25 MB of collision for one group of players at most, one run with slow files
and one with fast have the same hash after every step, and a save made at a cluster's edge loads the same.
