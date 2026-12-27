---
title: 'Cliffs, holes and caves'
description: 'What a height field cannot hold'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136f-ground-painted-and-blended
    references:
        - p6-ep-j136-ground-plants-and-water
---

Rock that overhangs and ground that opens, as models set into the field.

<!--more-->

## What remains

- **A hole** is a mask. The cook leaves those squares out, and Jolt's value for no collision does the same.
- **The ground's materials on any model,** by its place in the tile, so that a cliff or a boulder matches the ground
  it stands in.
- **A cave** is a model from Blender with its own collision, its mouth over the hole.
- **A tunnel** under a road is the same with two mouths. A stretch of road could be marked with it as with a [bridge](../../../terrain.md#bridges-tunnels-and-what-stands-beside-a-road), and the holes
  be made by the cook.

**Done when** the rover drives into a cave through a hole in a hillside and out again, and a cliff that overhangs
shows no change of material where it meets the ground.
