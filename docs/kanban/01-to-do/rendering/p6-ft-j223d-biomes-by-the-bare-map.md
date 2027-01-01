---
title: 'Biomes by the bare map'
description: 'The rules on the card, for less of its memory'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ep-j223-biomes
---

The [biomes](../../../terrain.md#biomes)' map alone on the graphics card, and what grows worked out there. What to do if the card's memory asks for it.

<!--more-->

## What it is

It was the user's first thought (2027-01-01), and **it was not tried.** [What is built](../../02-in-progress/rendering/p2-ft-j223a-biomes-on-the-ground.md) has the biome's number beside the cover of its own kinds, which the cook works out. Here the card has a byte a square metre of which
biome it is, and `plant_place.comp` works out the rest as it places each plant.

By reckoning, and not by measure, a tile of 256 m takes some 0.5 MB in place of 2.8 for biomes of up to six kinds, and 4.2 for up to ten.

## What it would take

- **The kinds' rules in the shader:** slope and height from the image of heights, which is there already, and the share of a kind's material from the ground's weights, by which of the tile's materials it is.
- **An image for what the card cannot know,** some four bytes a square metre: roads and holes, dead ground, and how deep and how far the nearest water is, and of which kind.
- **A place for paint by hand,** which is of one kind: an image for each painted kind on the tile, or a limit of a few.
- **How dark the ground is beneath,** which a pixel of ground reads and cannot work out for ten kinds: a channel of its own.
- **One source for the rules,** compiled for both as `plants.glsl` is, or the cook and the card would come to differ.

## First

Measure how much of a real frame's textures the covers are. In the small test ground all the textures together were 64 MB.

**Done when** the same plants stand as by the cook's cover, the memory saved and the placing's time are measured on the RTX 5060 Ti, and one of the two ways is taken out.

**Feature doc:** [terrain](../../../terrain.md#biomes).
