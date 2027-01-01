---
title: 'Views of a surface''s own values'
description: 'Colour, roughness, metal and a checker'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p0-ft-j238-views-that-show-what-things-cost
---

A surface as its material has it, with no light on it, and what in it cannot be real.

<!--more-->

The user's, from what was suggested with [J238](../../03-done/rendering/p0-ft-j238-views-that-show-what-things-cost.md) (2027-01-01), whose [rules for all such views](../../03-done/rendering/p0-ft-j238-views-that-show-what-things-cost.md#for-all-of-them) hold here.

- **What a material says** (`view albedo`, `view roughness`, `view metal`), unlit, as the lit programs have it after layers, decals and wetness.
- **What no real surface has** is marked there: a colour blacker than coal or whiter than snow, or half a metal where no edge or dirt explains it. It is shown and not refused: what an artist means is theirs.
- **A checker** over every surface (`view checker`), of squares of a known size, to see a texture stretched, turned or at another size than its neighbour's.

**Done when** each view gives a known material's own numbers at a pixel; a material put out of range on purpose is marked, and none of the engine's own is without a reason written down; a stretched texture is plain in the checker; and a frame with no view on costs what it did.
