---
title: 'A MetaHuman''s animated maps'
description: 'Wrinkle and blood-flow maps weighed by RigLogic'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j81-riglogic-and-dna-in-the-engine
---

A MetaHuman's animated maps, J81g, a step added to J81 the same day, as J81b left open how her 82
maps meet sixteen regions.

<!--more-->

**Read** (Betty's export and head DNA): three wrinkle normal maps and three blood-flow colour maps,
each her whole head map at an expression; ten masks whose 37 used channels are the regions, each
family's in their names' order from the first mask's red (from the channels' centroids); 82 animated
maps, a map's weight of a region each, the lips' four (`wm13`) weighed apart for maps 1 and 3, and
every colour output with its normal output's conditions.

**The scheme:** `wrinkleMasks`' x to z the masks each map reads, as bits, so a mask is read by
several maps, four regions each (`Geometry::kMaxWrinkleRegions` 48, from 16); an unnamed region with
no drivers a channel no region uses; ten mask slots and `wrinkleColor0` to `2`, which fill the
block's 32; a wrinkled draw's weights three palette matrices (`Render::kWrinkleMatrices`); the maps
faded in whole over the base's slope, their weights shared out past a sum of 1, and the colour maps
over the base colour map's texel (`wrinkles.glsl`'s `ReadWrinkles`, `WrinkleColour`).

**Cooked:** a MetaHuman source's `wrinkleRegions`, by mesh, each an animated map of its DNAs' or
empty, written into each level's extras (`Cook::MetaHumanSource`); `scripts/import-metahuman.sh`
imports the six maps and ten masks, binds them to the head's material and lists the head's 44
regions. **Decided** ([decisions](../../../decisions.md#rendering)): MetaHuman's maps on the wrinkle
scheme, changed as little as draws them, rather than a scheme of their own; a colour map weighed by
its normal map's regions.

**Test content:** the generated face's frown mask holds a blush on its green, read by map a as well
as b, with a colour map for a (`face-wrinkles-a-color.png`); `face-skin` and `blend-face` read the
masks so. Exit criterion as met: the geometry suite reads 48 regions and unnamed ones and refuses 49
and an unnamed one with drivers; the animation suite weighs an unnamed region 0, a set value under
its empty name taken by none; the render suite lays 44 regions over three matrices and drops one
past 48, and finds the new slots; the cook suite cooks a MetaHuman's regions, one weighed by its
rig's map from a clip, and refuses three bad ones; a new reference view, `wrinkles-blush`, checked
by eye; the other 51 unchanged to the pixel on lavapipe; Betty in `scripts/metahuman-check.sh`
(cooked in 654 s, 41 MB of textures): her clip-driven face creased at the brows, as her rest frame
is not, her colour maps' flush as subtle as they hold it (a level or two of 255 on the forehead, 18
at a shut lid) ([wrinkle maps](../../../characters.md#wrinkle-maps))
