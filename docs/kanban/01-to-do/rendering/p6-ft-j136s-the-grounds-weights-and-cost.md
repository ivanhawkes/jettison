---
title: 'The ground''s weights and cost'
description: 'What an artist is shown in the running game'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136f-ground-painted-and-blended
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136q-ground-made-in-blender
---

Views and numbers that say why ground looks as it does, and what it costs.

<!--more-->

## What remains

- **Views** beside [those there are](../../../rendering.md#the-debug-views): `ground-weights`, a colour a material;
  `ground-cost`, how many textures each pixel reads; tiles and clusters by a line.
- **A readout** in the renderer's panel: triangles, pages, texture and collision memory of the ground, each against
  its budget, and the tiles nearest to eight materials.
- **A smear to find by them:** white star-shaped specks in a regular grid on the dirt of the hill's west side (`sequence cave`), the highest stones of the rock showing through where its rule by slope gives it a little weight, so
  that the texture's repeat is plain to see. They were there before the cave was (J136i).
- **A time of its own.** The ground shares the opaque pass, so it has none today. Whether to split the pass in
  development builds is to be settled here.

**Done when** a tile over its budget is found from the panel, and a stray smear of a material from the view.
