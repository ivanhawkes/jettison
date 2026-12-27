---
title: 'Ground in clusters'
description: 'Kilometres of ground, loaded a cluster at a time'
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

Ground of 8 km and more, in clusters of 4 by 4 tiles, each a [piece](../../../streaming-a-world.md#what-a-piece-is)
(required by the user, 2026-12-27).

<!--more-->

## What remains

- **A cluster's group:** its tiles, their weights and far colour, its road images, models and decals, and the
  density of its plants. Loaded by the camera within 1.25 km, drawn within 1, and let go beyond.
- **A far model a cluster,** cooked from its heights, 256 KiB at most and always loaded, with a skirt as deep as its
  error.
- **The change** between them once all 16 tiles are in, by the dithered fade there is.
- **Collision** all held, one height field a cluster: 420 MB at 8 km.
- **Measured:** triangles and pages with 16 clusters in; the slowest cluster from a cold disk.

**Done when** a field 8 km square is crossed at 50 m/s with no gap, no cluster missing and no frame late, and with
no more than 48 MiB of geometry always loaded.
