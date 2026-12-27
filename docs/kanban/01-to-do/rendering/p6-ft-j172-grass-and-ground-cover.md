---
title: 'Grass and ground cover'
description: 'Low plants painted on, placed by the GPU'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136f-ground-painted-and-blended
        - p6-ft-j136h-ground-seen-from-far-off
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136b-plants-by-the-thousand
---

Grass, and then what grows low among it, painted on in Blender with a brush (asked for by the user, 2026-12-28).

<!--more-->

Split from [plants by the thousand](p6-ft-j136b-plants-by-the-thousand.md), which keeps what is solid.

## Built

- **Grass** on the sample's hills, wherever they are of grass: [what it is made from](../../../terrain.md#plants) and [how it is drawn](../../../rendering.md#plants).
- **Long grass** (the user's: "there should be some groupings of long grass"), a kind of its own: 0.4 to 0.9 m high, its blades arching, some with heads of seeds and
  some of straw, swaying more than the short. It stands in groups with short grass or bare ground between, here and there by itself and more where grass meets dirt, and by its own paint.
- **The add-on** [paints a kind as it does a material](../../../painting-ground.md#painting-plants), tinting the ground by what is painted.

## What remains

- **Ground cover:** clover, a fern, two wildflowers and a low shrub.

**Done when** a stroke in Blender brings each of them up in the running game; they sway with no trails and end with no ring; they cost 1 ms at most at 1440p on the RTX 5060 Ti, and 2.5 at the
costly level; and turned off they cost nothing.
