---
title: 'Views of a surface''s own values'
description: 'Colour, roughness, metal and a checker'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-02'
    due: null
    dependencies: null
    references:
        - p0-ft-j238-views-that-show-what-things-cost
---

A surface as its material has it, with no light on it, and what in it cannot be real.

<!--more-->

The user's, from what was suggested with [J238](p0-ft-j238-views-that-show-what-things-cost.md) (2027-01-01), whose [rules for all such views](p0-ft-j238-views-that-show-what-things-cost.md#for-all-of-them) hold here.

- **What a material says** (`view albedo`, `view roughness`, `view metal`), unlit, as the lit programs have it after layers, decals and wetness.
- **What no real surface has** is marked there: a colour blacker than coal or whiter than snow, or half a metal where no edge or dirt explains it. It is shown and not refused: what an artist means is theirs.
- **A checker** over every surface (`view checker`), of squares of a known size, to see a texture stretched, turned or at another size than its neighbour's.

## Built (2027-01-02)

- **`view albedo`, `view roughness` and `view metal`** come from the lit programs themselves, built a second time with `SHOWS_VIEW` ([a surface's own values](../../../rendering.md#a-surfaces-own-values)), so they are after the maps, the layers, the decals and the blending of the ground. The pixel is the number, and all three are at the pointer. There is no wetness yet ([J136j](../../01-to-do/rendering/p6-ft-j136j-tracks-and-wet-ground.md)); what comes of it before the light will be in them with no more work.
- **What no real surface has** is striped and said at the pointer: a colour all under 0.02 or all over 0.9, linear, and a metal from 0.2 to 0.8 that does not change from a pixel to the next. Bare metal and clear glass may be as white as they like. The numbers are best guesses and a game's to set.
- **The engine's own:** each material of the test content is drawn and looked at by a test, which has the reason for each of those marked and fails at one without. Most are white for a scene to colour, painted plate of one number all over, or black paint. Three of the samples' are marked, and their own files say why.
- **`view checker`:** squares of 128 texels where the program reads its texture, 25 cm at 512 texels a metre, with an arrow to the texture's top.
- `scene/surfaces.yaml` has a texture right, stretched, turned and twice as fine, and balls out of range on purpose.

**Not covered**, and said on the key: windows, water, grass and the ground's other plants, smoke, the sky, trees far enough off to be pictures, and what only glows; and decals in the checker.

**A frame with no view on costs what it did:** the same SPIR-V, and [the timings with J239's](p0-ft-j239-views-of-overdraw-and-of-shadows-cost.md#built-2027-01-02).

**Done when** each view gives a known material's own numbers at a pixel; a material put out of range on purpose is marked, and none of the engine's own is without a reason written down; a stretched texture is plain in the checker; and a frame with no view on costs what it did.
