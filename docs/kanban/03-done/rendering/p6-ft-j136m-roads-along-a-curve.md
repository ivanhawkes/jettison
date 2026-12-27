---
title: 'Roads along a curve'
description: 'The ground rises to meet the road'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies:
        - p6-ft-j136f-ground-painted-and-blended
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136q-ground-made-in-blender
        - p3-ft-j152-wheeled-vehicles
        - p3-ft-j156-navigation-meshes
        - p6-ft-j168-bridges-kerbs-and-rings
---

A road drawn as a curve in Blender, the ground raised or cut evenly between its nodes (asked for by the user, who
praised it most in CRYENGINE, 2026-12-27).

<!--more-->

The fourth step of the [terrain design](../../../terrain.md#roads): [as built](../../../terrain.md#roads-as-built), and [how one is
laid](../../../painting-ground.md#laying-a-road). Nothing is done at run time.

- **A road file**, text under `defs/roads/<terrain>/`: nodes with place, handles, width, bank and shoulder; its materials, its strip, and the steepest climb
  and bank it may have without a warning.
- **The cook** (`source/tools/cook/Roads.cpp`) raises and cuts the whole field before it is cut into clusters, paints the shoulder and the road over all other paint, and
  writes an image of where the strip lies for the tiles that have one. The source heights are never written.
- **The ground's program** has a variant, `road`, that lays J164's strip by that image. The renderer reads textures of half floats for it.
- **The add-on** opens the roads as curves, raises the ground that is seen by a modifier as a node moves, and saves the text. New Road, Set on Ground, and a node's
  width, bank and shoulder are in the panel.
- **The sample's road** is 500 m, laid through the add-on: over the dip, up into the eastern hills and back ([the road](../../../sample-game.md#the-road)).

**Decided** ([rendering](../../../decisions.md#rendering)): one formula written twice and held alike by a table; an even climb rather than an ease at each node; the
curve's own handles in the file; the strip in the ground's program and not a decal.

**Met:**

- The cook and the add-on make the same of 291 places on and round two roads that cross, to a millimetre (`cook`, `blender_ground`).
- A road over a join of clusters has the same heights, paint and strip in both to the byte, and its lines run on over it.
- A tile no road reaches, and a terrain whose road is taken away, cook to the bytes they had without it. The sample's content of before,
  cooked by this cook, was the same in every file but the record of the cook.
- The rover drives the sample's road from end to end at up to 9.6 m/s, every wheel that touches on tarmac, by the wheel's own cast (`sample-ground`).
- A node dragged shows on the ground at once, and dragged back leaves it as it was, the heights saved untouched.

**Left out:** bridges and tunnels, kerbs, a road that closes on itself, and a crossing's own lines, with a junction and a bridge in the sample, went to
[J168](p6-ft-j168-bridges-kerbs-and-rings.md). Roads that cross are mixed and plain there, and tested, but the sample has none.

**Not seen:** the road tools in a window, by hand. Blender without one ran the same operators, and moved the nodes itself. What a road costs a frame is [measured](../../../terrain.md#measured) since.
