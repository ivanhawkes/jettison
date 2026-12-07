---
title: "Skin's scattering radius as Unreal's"
description: 'The profile converted, and the scatter map read'
date: '2026-12-07'
author: Ivan Hawkes
params:
    completionDate: '2026-12-07'
    due: null
    dependencies:
        - p2-ft-j58a-pre-integrated-skin
    references:
        - p0-ft-j105-transmission-through-thin-skin
        - p6-ft-j80-screen-space-subsurface-if-skin-asks
---

A MetaHuman's skin scattering as far as Unreal scatters it: the profile's mean free path turned into our
radius, and scaled by the scatter map the import does not read yet.

<!--more-->

## Why

The import writes the profile's mean free path as the skin's radius as it is, but ours is the
root-mean-square distance light travels ([skin](../../../rendering.md#skin)), and Unreal's is not
([how far Unreal scatters](../../../metahuman-shading.md#how-far-unreal-scatters)). Betty's, in
millimetres by colour:

| | Red | Green | Blue |
| --- | --- | --- | --- |
| Ours now, the mean free path | 1.05 | 0.41 | 0.26 |
| Unreal's profile, as a root-mean-square distance (6.88 times it) | 7.23 | 2.80 | 1.81 |
| The same at her scatter map's median, 0.305 | 2.20 | 0.85 | 0.55 |

So ours scatters a little under half as far as Unreal's. Both steps are needed: the map without the
conversion would leave ours at a seventh.

## What remains

- **The conversion**, in `scripts/import-metahuman.sh`: `meanFreePathColor` times `meanFreePathDistance`,
  times √14 / (0.6 p), p Burley's 1.85 − A + 7|A − 0.8|³ at `surfaceAlbedo` A, by colour; 6.88 at Betty's
  white. `worldUnitScale` multiplies it too, as ten times its value: 1 at her 0.1.
- **The scatter map as one number a material**: the median of `maps.headScatter` and of
  `maps.bodyScatter`, linear (the maps are sRGB) and leaving out the empty texels, times the radius. On
  the skin it hardly varies: 0.28 to 0.32 on the head and 0.29 to 0.33 on the body, from the 5th
  percentile to the 95th.
- **The light through skin kept as it is**: its reach is `kSkinThroughReach`, 30, times the widest radius,
  set by eye beside Unreal at today's radius
  ([J105](../../02-in-progress/characters/p0-ft-j105-transmission-through-thin-skin.md)), so it is set again
  at the new one, about 14 for the same depth. The generated face's reference views use it too.
- **The map per pixel only if the number falls short.** The head's material has no texture slot free
  (its wrinkle maps take the last of the block's 32), so it would share another map's channel.
- **The import's test** for a given map, an absent one and an albedo that is not white, and
  [characters](../../../characters.md#a-metahuman-from-its-dna), which says the mean free path is the
  radius.

## Built (2026-12-07)

The conversion as above, and the scatter map read **by the pixel** rather than as one number: it is black
on her painted clothes, whose edges the skin coloured, and the material block has had 48 slots since J59b,
so `mesh`'s `skin` slot takes it. `kSkinThroughReach` is gone: at the right radius the profile's own
depth is enough, beside the new backlit frames, where Unreal's ears are all but black
([light through skin](../../../rendering.md#light-through-skin)).

Exit criterion, met but for the last part, which the new frames replaced: Betty imported
Unreal's `key-strands` closer than before, and her backlit ears as J105 left them.
