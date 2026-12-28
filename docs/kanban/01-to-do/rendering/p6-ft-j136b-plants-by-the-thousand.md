---
title: 'Plants by the thousand'
description: 'Boulders, logs and pebbles by a mask'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p0-ft-j136a-terrain
        - p6-ft-j136f-ground-painted-and-blended
    references:
        - p6-ft-j172-grass-and-ground-cover
        - p6-ep-j136-ground-plants-and-water
---

What lies on the ground by the thousand and is no plant: boulders, logs, trunks and pebbles, too many to be entities. Grass and what grows low are
[J172](../../03-done/rendering/p6-ft-j172-grass-and-ground-cover.md)'s, and trees are [J173](../../03-done/rendering/p2-ft-j173-trees-from-parts.md)'s.

<!--more-->

## What remains

- **Solid** (boulders, logs, trunks; as a guide 10 cm and up): placed by the cook into the cluster's definition, so
  that a server has them, a compound a tile. Named by layer, square and number, so that repainting one place renames
  nothing elsewhere ([J160](../../03-done/simulation/p1-ft-j160-authored-things-known-by-name.md)). A felled one becomes an
  entity; how it leaves the compound is to be settled here.
- **By a painted mask or a material's weight,** within limits of slope and height, as [plants](../../../terrain.md#plants) are, so that painting gravel lays pebbles. The add-on paints it.
- **Pebbles,** drawn only, are a kind of plant that does not sway. What they need besides, if anything, is to be seen.
- **Rays:** the nearest plants and pebbles alone, still. Their shadow start allows for the sway. No ray hits a plant now.

**Done when** a stroke of gravel brings its pebbles, and a server and a client agree where every boulder is, the same to the byte every run.
