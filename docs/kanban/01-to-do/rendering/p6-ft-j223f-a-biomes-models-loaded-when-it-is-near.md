---
title: 'A biome''s models loaded when it is near'
description: 'Worth it once trees are in the lists'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ep-j223-biomes
---

Only the models and textures of the [biomes](../../../terrain.md#biomes) near by are on the graphics card.

<!--more-->

## Why not yet

The card for biomes took the models to cost more than any map. They do not: a biome of five kinds has 4 to 11 models, 0.5 to 0.8 MB with all their levels, and its plants have no textures at all, being coloured by their materials. A tile's cover is 2.8 to 4.2 MB. Trees have textures, some 50 MiB for the sample's one, and
they come with [J223b](p2-ft-j223b-trees-placed-by-biome.md).

## What remains

- **Load by nearness:** now every kind of a terrain is loaded as soon as the terrain is, and stays. By the coarse list of biomes each tile has in the index, a kind is wanted when a tile with its biome is as near as the kind is drawn, and some way more.
- **Textures shared** among kinds of one family, once any plant has one.

**Done when** the models of a biome 1 km off are not on the card, and none of its plants shows late to a camera at 50 m/s.

**Feature doc:** [terrain](../../../terrain.md#biomes).
