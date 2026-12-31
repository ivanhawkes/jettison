---
title: 'Trees placed by biome'
description: 'Solid, by the cook, the same on every machine'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: 
        - p2-ft-j223a-biomes-on-the-ground
    references: 
        - p2-ep-j223-biomes
        - p6-ft-j136b-plants-by-the-thousand
        - p2-ft-j173-trees-from-parts
---

Trees are listed in a biome beside its plants, and the cook places them.

<!--more-->

## What remains

- **A biome's trees:** which [trees](../../../trees.md), how many to a hectare, how far apart at least, and the range of their sizes. Slope, height and water limit them as they do plants.
- **Placed by the cook** into the cluster's definition, since a car and a person strike them: a server has them, and they come and go with
  [their cluster](../../../terrain.md#clusters). Spacing holds across the edges of tiles and clusters.
- **Named by layer, square and number,** so that repainting one place renames nothing elsewhere. It is one way of placing with
  [boulders and logs](p6-ft-j136b-plants-by-the-thousand.md), built once: whichever comes first builds it.
- **Boulders and logs** may stand in a biome's list beside its trees, as solid and placed the same way.
- **The sample's wood** becomes a biome of beeches, and `Wood.cpp`'s placing goes. `wood on` and `wood off` stay, as the wood costs more than all the rest.

## Why

The sample places its thousand beeches in code, which no artist can change, and which no other game has.

**Done when** the sample's wood comes from a biome, and a server and a client agree where every tree is, to the byte, every run.

**Feature doc:** [trees](../../../trees.md).
