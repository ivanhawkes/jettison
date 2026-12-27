---
title: 'Ground in many tiles'
description: 'Kilometres of ground, streamed'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p0-ft-j136a-terrain
    references:
        - p6-ep-j136-ground-plants-and-water
        - p2-dl-j154-streaming-a-world-designed
        - p2-ft-j144-groups-placed-as-one
---

Ground of some kilometres, each tile a [piece](../../../streaming-a-world.md#what-a-piece-is).

<!--more-->

## What remains

- **A tile as a piece,** named by its row and column: its collision in the definition, all held from the start (some
  45 MB for 4 km square at a sample a metre), and its model in the group.
- **What is drawn** streams by the camera, by [pages](../../../rendering.md#streaming-meshlets) and [texture
  levels](../../../rendering.md#streaming-textures). The coarsest meshlets of every tile stay, and are the far view.
- **Measured:** the triangles and pages that kept edges cost with 256 tiles. Skirts in their place if it shows.

**Done when** a field 4 km square is crossed at 50 m/s with no gap, no tile missing and no frame late, within the
geometry and texture budgets.
