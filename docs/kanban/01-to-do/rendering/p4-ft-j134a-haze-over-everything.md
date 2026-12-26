---
title: 'Haze over everything'
description: 'One haze for surfaces, glass, sprites and rays'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j134-fog-and-light-shafts
        - p4-ft-j27-rendering-not-yet-placed
---

One haze by distance and height, over everything the frame shows, and a planet's air over what stands in it.

<!--more-->

## What remains

- **A scene's haze:** a colour, a density and how fast it thins with height, worked out in closed form, with no grid.
- **A planet's air** over a mesh and a transparent draw, moved here from [J27](p4-ft-j27-rendering-not-yet-placed.md):
  the `planet` program hazes its own surface and `atmosphere` the sky, so a ship or a building in the air has none.
- **One function** gives the light added and the share let through between two points. A full-screen pass lays it over
  the opaque surfaces, after the glossy reflections and before the transparent draws; each transparent draw and
  particle asks it for itself; a reflection's ray asks it for its own way.
- **The sky** is hazed by the scene's haze only as far as that reaches, so stars show over a low mist.

**Done when** a row of crates, panes and smoke running into haze fades evenly, and so does its reflection; a tower in
a planet's air is hazed as the ground at its foot is; a scene with no haze is the same to the byte and costs nothing;
and the cost is measured.
