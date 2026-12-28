---
title: 'Maps laid over the ground'
description: 'Colour and normal, for a terrain or a tile'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies:
        - p6-ft-j136h-ground-seen-from-far-off
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136q-ground-made-in-blender
---

A colour map and a normal map laid over a whole terrain, or over one cluster or tile of it, made in World Machine, Gaea or the like or
painted in Blender (the user's, from their artists, 2026-12-28). It began as an artist's hand on [the far
colour](../../../terrain.md#far-off) alone.

<!--more-->

Before it the far image was made from the materials alone, so a field was one even green for as far as it went, and a slope had no more shape than its triangles.

What there is now: [the maps](../../../terrain.md#maps-laid-over-it), [taking them in and painting them](../../../terrain.md#ground-made-in-blender), and
[how an artist does each](../../../painting-ground.md#painting-colour-over-the-ground).

- **Colour:** a PNG over the whole terrain, a cluster or a tile, any of them together. Each material is multiplied until its mean is the map's colour, near by the shader and far by the cook, from one source.
- **Normal:** in place of the ground's own, with the materials' lying on it. A cluster's far model has one too.
- **Import Tiles** (Blender): heights, a material's paint, colour or normals, from World Machine's or Gaea's names, or one picture. It finds which way up each tile is, whether tiles share the samples
  along their edges, and which way green runs, by the heights.
- **Colour** (Blender): both maps are drawn over the ground, and the colour is painted with Blender's brush.
- **The sample's hills** have a pair of 4096 texels a side (`scripts/make-ground-maps.py`, [the hills](../../../sample-game.md#the-hills)).

**Decided** ([rendering](../../../decisions.md#rendering)): a tint for each material and not one for the blend; the normal replaces the ground's; maps that differ at a join are named and laid;
no areas of free shape; no brush for normals.

**Met:**

- A dry patch is seen on the sample's grass from 1 km, 150 m and 10 m, with no line between.
- Gullies of the 4096 normal map are lit from 1 km and from 10 m on the sample's hills, which are smooth in the heights.
- The sample's content with no maps, cooked by this cook, was the same to the byte in every file but the cook's record, and its reference views were the same (stages 2 and 3).
- Tiles cut from the hills' heights come back to the bit through each numbering, order, format and flip, and nothing else in the content is changed (`blender_ground`).
- A map's own bytes are what is opened, and saved, where nothing is painted. In Cycles the ground has the map's colour, and faces as its normals say, to 0.02.

**What it costs** is [measured](../../../terrain.md#measured): 0.13 to 0.32 ms at 1440p on an RTX 5060 Ti, and 5.6 MB of memory for each map of a tile of 2048.

**Fifteen reference views are retaken,** all the ground sample's, for its hills' new look.

**Not tried:** a real export of World Machine or Gaea, the maps on Windows, the panel and the brush in Blender's window by hand, and whether Blender's own view (EEVEE) has room for the maps' images over ground of
eight materials with a road. The add-on ran with no window, and its pictures were by Cycles.
