---
title: 'Biomes'
description: 'Plants by the kind of country they are in'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: 
        - p6-ep-j136-ground-plants-and-water
---

A desert, a plain, a pine wood and a jungle on one map, each with its own plants and trees, and trees that change what grows beneath them.

<!--more-->

## What it is

The user's (2027-01-01): "conifer forests typically kill off most other plants, deserts are different to plains, and forests, and jungles."

A kind of plant goes by the ground's material, one a kind, by slope and height, by paint, and by the water near it (J222) ([plants](../../../terrain.md#plants)). Nothing says
what country a place is. A terrain has eight kinds of plant at most, too few for four countries. The sample's trees are placed by code (`Wood.cpp`), and what
grows low knows nothing of them.

## What holds for all three

- **Settled as the ground is cooked,** by whole numbers from a seed, the same in every run and on every machine. A frame pays for what it draws and not for how it was chosen.
- **Text files and paint,** as the plants have now, so an artist or a mod adds a biome and touches no code.
- **What says nothing of biomes stays as it is,** to the byte.

## Cards

- [ ] [Biomes on the ground](../../02-in-progress/rendering/p2-ft-j223a-biomes-on-the-ground.md)
- [ ] [Trees placed by biome](../../01-to-do/rendering/p2-ft-j223b-trees-placed-by-biome.md)
- [ ] [Plants that smother others](../../01-to-do/rendering/p2-ft-j223c-plants-that-smother-others.md)
- [ ] [Biomes by the bare map](../../01-to-do/rendering/p6-ft-j223d-biomes-by-the-bare-map.md)
- [ ] [Biomes painted in Blender](../../01-to-do/rendering/p2-ft-j223e-biomes-painted-in-blender.md)
- [ ] [A biome's models loaded when it is near](../../01-to-do/rendering/p6-ft-j223f-a-biomes-models-loaded-when-it-is-near.md)
