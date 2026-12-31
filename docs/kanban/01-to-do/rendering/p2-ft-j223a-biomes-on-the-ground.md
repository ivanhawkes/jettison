---
title: 'Biomes on the ground'
description: 'Each a file of what grows there, painted or ruled'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: 
        - p2-ep-j223-biomes
        - p6-ft-j172-grass-and-ground-cover
---

A biome is a file that lists what grows in it and how thick. An artist paints where it is, or gives it rules.

<!--more-->

## What remains

- **The file,** `defs/biomes/<name>.yaml`: its ground cover, plants and pebbles alike, each with how much of its own density it has there. A kind may be in several. What is no plant
  says so, and no dead ground or shade thins it. A terrain names its biomes in
  the order they are laid, as it does its materials.
- **Where it is:** by rules laid first (height, slope, and how near water is, and of which kind), then by paint, which wins, as [the ground's paint](../../../terrain.md#the-paint) does. The
  Blender add-on paints it. What no biome claims is the first of the list.
- **The paint is a grey image a biome a cluster,** as a material's is, at one texel a square metre (the user's, 2027-01-01): half as fine as a material's, which is enough for a country. Large even
  areas pack to next to nothing. It is a source: the cook works it into the [images of what grows](../../../terrain.md#plants) that are there already, so a frame and the card's memory do not know it.
- **One small map is kept for the game,** the strongest biome of each few metres, a byte each, in the cluster's definition: for a sound of the place, its weather, or what lives there. A
  server has it too.
- **What a kind says for itself still holds:** its material, slope, height and water limit it inside its biome. A kind in no biome grows as it does now.
- **Where two meet,** plants of both stand among each other over a width the terrain gives, thinning one into the other. No line, and no gap.
- **Eight kinds a tile, not a terrain.** A tile over the limit is refused, naming it and its kinds, as a tile's materials are.
- **Shown** on the ground sample: two or three countries that meet where the camera can see them, in pictures for the user before any view is recorded.

## To settle first

- Whether a biome also lays the ground's materials (sand in a desert) or only follows them. Leaning to only plants and trees at first: materials have rules of their own.
- What a tile costs in images on the card when each has its own kinds, and how near two countries may meet before a tile goes over the limit.

## Why

Four countries on one map cannot be told apart by material alone, and painting each kind by hand does not carry to a large world.

**Done when** one terrain has more than eight kinds over all of it, a border between two biomes shows no line, and a terrain without biomes cooks to the same bytes.

**Feature doc:** [terrain](../../../terrain.md#plants).
