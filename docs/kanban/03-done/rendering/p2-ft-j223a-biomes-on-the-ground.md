---
title: 'Biomes on the ground'
description: 'Each a file of what grows there, painted or ruled'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-01'
    due: null
    dependencies: null
    references: 
        - p2-ep-j223-biomes
        - p6-ft-j172-grass-and-ground-cover
---

A biome is a file that lists what grows in it and how thick. An artist paints where it is, or gives it rules.

<!--more-->

## What was built

The foundations (the user's, 2027-01-01). How it works is in [terrain](../../../terrain.md#biomes), for artists in [painting ground](../../../painting-ground.md#countries-of-their-own-plants), and why in [decisions](../../../decisions.md).

- **The file,** `defs/biomes/<name>.yaml`, and the terrain's list of them in the order they are laid. What is no plant says `living: false`.
- **Where it is:** height, slope, and how near water is and of which kind, then paint, a grey image a biome a cluster of one texel a square metre.
- **Where a spot's cover is looked up:** the tile's image says which biome each half metre is, and its channels are that biome's. Measured beside the other way, a channel for each kind of the terrain: no difference in time, and less of the card's memory ([the numbers](../../../decisions.md)).
- **Mixed where two meet,** by the cook, over a width the terrain gives.
- **The map for the game,** the strongest biome of each 4 m, in the index: `Geometry::BiomeAt`. A server has it.
- **A switch,** `growByBiome`, for a picture with and without.
- **Patches of plants passed over** where their biome has no ground, by a list a tile of what each 16 m has. Before it every kind was sought all over its tile, and once, in an earlier layout of the test ground, twenty kinds went past the 16,384 patches a frame has.
- **Timed** with twenty kinds on the RTX 5060 Ti: the list takes 0.09 to 0.16 ms off the frame ([the numbers](../../../decisions.md)).

**Tested** by the cook's suite (27 kinds in one tile, the mixing, the joins of tiles and clusters at every level, the same picks at every cook with a row of them pinned, the rules, a pebble on dead ground, the switch to the byte, every refusal), by geometry's (the map) and by render's (the patches).

**A terrain without biomes** cooks to the same bytes: the ground sample's and the test content's 960 files were compared with those of the cook before.

**The card's memory for each biome,** counted from the small test ground's files: 4 to 11 models of 4,300 to 7,100 vertices with all their levels, 0.5 to 0.8 MB; no textures, as plants are coloured by their materials; and 2.8 or 4.2 MB a tile for the cover, for up to six kinds or ten. So the cover is the dearest, and loading models by nearness is [not worth it yet](../../01-to-do/rendering/p6-ft-j223f-a-biomes-models-loaded-when-it-is-near.md).

## What was settled by looking

- **The user's look** (2027-01-01): "the biome border looks right". The pictures and a film across the border, with biomes and without, are in `build/show/2027-01-01-two-biomes-meeting`.
- **Dark squares on the lighter side of a border,** seen from above, were the shade of plants, laid by the same chance as the plants a half metre at a time. They went with every kind's `shade` at 0 and with `border` at 0, stayed with every kind drawn to 300 m, and were never there without biomes. The shade is now the
  mean of the biomes mixed there, and no plant moved.
- **Three reference views** hold it, `ground-biomes` from eye height, `ground-biomes-high` and `ground-biomes-down`, of a ground the build makes (`make_biome_ground.py`, beside the sample). The sample's own hills have no biomes yet.

[Painting biomes in Blender](../../01-to-do/rendering/p2-ft-j223e-biomes-painted-in-blender.md) and [the bare map](../../01-to-do/rendering/p6-ft-j223d-biomes-by-the-bare-map.md), the user's first thought, which was not tried, have cards of their own.

**Done when** one terrain has more than eight kinds over all of it, a border between two biomes shows no line, and a terrain without biomes cooks to the same bytes. All of it holds.

**Feature doc:** [terrain](../../../terrain.md#plants).
