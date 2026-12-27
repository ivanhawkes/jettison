---
title: 'Maps laid over the ground'
description: 'Colour and normal, for a terrain or a tile'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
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

The far image is made from the materials alone, so a field is one even green for as far as it goes, and a slope has no more shape than its
triangles.

## What remains

- **Colour.** A map of any size over the whole terrain, a cluster or a tile, each finer one over the coarser, its alpha saying how much it covers. It lies over the
  painted materials and does not replace them: the same tint goes on them near and into the far image, so the two agree. A map keeps its own detail, up to 4K a tile.
- **Normal.** Laid in the same way, in place of the ground's own normal and not added to it. The materials' normals lie on it near, and it is what is lit far off.
  Materials' rules by slope go on using the heights.
- **Joins.** Maps cut from one picture meet with no line, whether their samples are shared along an edge or not. A tile with a map beside one with none has no line either.
- **Roads, kerbs and tunnels** are not tinted.
- **Tiled exports taken in:** a folder of World Machine's or Gaea's tiles, heights, masks, colour and normals, written under our names. World Machine first: the user has
  an old licence of it.
- **Blender:** the add-on shows both maps, takes in a picked file for each and paints the colour.
- **The sample's hills** get a pair of 4K maps made by a script.

Ground with no map is drawn as it was, to the byte, and costs nothing more.

## Stages

1. The design. 2. Colour. 3. Normal. 4. Tiled exports taken in. 5. Blender, and the artists' guide. 6. The sample's maps, pictures and timings.

**Done when** a dry patch painted over a green hill is seen on it from 1 km and from 10 m with no line between, and gullies in a 4K normal map are lit from 1 km and from
10 m over ground of plain slopes.
