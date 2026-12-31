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
  areas pack to next to nothing. It is a source: what the game is given of it is [to be settled](#to-settle-first).
- **One small map is kept for the game,** the strongest biome of each few metres, a byte each, in the cluster's definition: for a sound of the place, its weather, or what lives there. A
  server has it too.
- **What a kind says for itself still holds:** its material, slope, height and water limit it inside its biome. A kind in no biome grows as it does now.
- **Where two meet,** plants of both stand among each other over a width the terrain gives, thinning one into the other. No line, and no gap.
- **As many kinds as a biome lists,** wherever it lies: several biomes in one tile of 256 m have each their full cover. The limit is a biome's, and one over it is refused by name.
- **Shown** on the ground sample: two or three countries that meet where the camera can see them, in pictures for the user before any view is recorded.

## To settle first

- Whether a biome also lays the ground's materials (sand in a desert) or only follows them. Leaning to only plants and trees at first: materials have rules of their own.
- **Where a spot's cover is looked up.** Now the cook writes how much of each kind grows, a channel a kind, in two images a tile: eight kinds a tile, whatever the biomes, which is too few where
  countries meet. Tried first (the user's, 2027-01-01: biomes to the metre, not to the tile): the biome map itself goes to the card, a byte a square metre, and `plant_place.comp` looks up the biome's list there. What
  the cook works out besides (slope, water, dead ground, paint by hand) needs a place then too, for a kind or for all. Measure both, in memory and in the placing's time on the RTX 5060 Ti; if the
  first is dearer than it is worth, the images stay, with a limit of eight a tile.
- **The graphics card's memory is the budget that counts** (the user's, 2027-01-01): it is what most players have least of, and main memory is not short. So the map stays in main memory, 1 MB a
  cluster, and the card has the part within the plants' reach of the camera. The models and textures of all the kinds will cost more than any map: count them for each biome, load those of the biomes near
  by alone, and have kinds of one family share a texture. The measurements give the memory by each of these.

## Why

Four countries on one map cannot be told apart by material alone, and painting each kind by hand does not carry to a large world.

**Done when** one terrain has more than eight kinds over all of it, a border between two biomes shows no line, and a terrain without biomes cooks to the same bytes.

**Feature doc:** [terrain](../../../terrain.md#plants).
