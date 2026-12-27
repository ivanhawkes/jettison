---
title: 'Ground seen from far off'
description: 'One small colour image a tile'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136f-ground-painted-and-blended
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136b-plants-by-the-thousand
        - p4-ep-j135-bounced-light
---

Hills that show no repeats, and one cheap answer to what colour the ground is.

<!--more-->

## What remains

- **The far colour,** an image a tile, made by the cook from the weights and the materials, and painted over if
  wanted.
- **At a distance** it takes over from the blend, by some 200 m; nearer, it tints it.
- **A ray's hit** reads it and never the blend: a hit of its own for the program, beside [those there
  are](../../../rendering.md#reflections-by-rays).
- **Plants** take their tint from it ([J136b](p6-ft-j136b-plants-by-the-thousand.md)).
- **An image a cluster** of 512 texels for its far model, made from the tiles'.
- **How much sky each place sees** in its alpha, from the heights, so that valleys darken for nothing.
- **The tint** is the far colour over the material's own average, so that near and far agree.

**Done when** a hillside at 1 km shows no repeat, a mirror shows the ground in its colours, and a view that is mostly
far ground costs less than one that is near.
