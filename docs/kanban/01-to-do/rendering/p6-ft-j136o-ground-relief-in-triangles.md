---
title: 'Ground relief in triangles'
description: 'Stones and ruts with an outline'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136k-ground-close-to-the-camera
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136j-tracks-and-wet-ground
---

The dearer way to relief: real triangles near the camera, where [parallax](p6-ft-j136k-ground-close-to-the-camera.md)
leaves the outline flat. An option, tried and measured before it is promised.

<!--more-->

## What remains

- **Near triangles split** in the mesh stages, each edge by its own length and distance, so that both sides agree and
  nothing opens.
- **Points moved down** by the same relief the blend reads, 5 cm at most, and by the tracks; faded to nothing before
  the splitting stops.
- **The same function** in the prepass, the shadows and the motion, with last frame's camera for last frame's place.
- **Bounds** grown by the most a point can move. Collision and rays do not see it.
- **No mesh shaders:** parallax instead.

**Done when** a rut shows its edge against the light, no crack or crawl shows as the camera moves, the cost is
measured against parallax at 1440p, and the user has judged whether it is worth it.
