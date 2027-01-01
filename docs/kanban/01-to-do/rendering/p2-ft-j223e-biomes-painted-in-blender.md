---
title: 'Biomes painted in Blender'
description: 'With the same brushes as plants and materials'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ep-j223-biomes
---

The Blender add-on paints where a [biome](../../../terrain.md#biomes) is, as it paints a material or a plant.

<!--more-->

## What remains

- **A list of the terrain's biomes** in the Ground tab, and a brush for each, into `terrain/<name>/biomes/<biome>/r<row>-c<column>.png`, one texel a square.
- **Seen** as a tint a biome, its rules worked out too, since a biome by height or by water has no paint to show.
- **A plant's paint inside a biome** starts at the middle grey, since every kind a biome lists grows there by itself. The add-on starts it at black for a kind with no `material`, which would take the plant away from the rest of the cluster.
- **The artists' guide** says that it is not there yet, in [painting ground](../../../painting-ground.md#countries-of-their-own-plants).

**Done when** a biome painted in Blender is in the running game after Save Ground.

**Feature doc:** [terrain](../../../terrain.md#biomes).
