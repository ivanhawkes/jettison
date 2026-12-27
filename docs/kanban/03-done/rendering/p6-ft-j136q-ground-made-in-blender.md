---
title: 'Ground made in Blender'
description: 'Paint, heights and roads, near as drawn'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies:
        - p6-ft-j136f-ground-painted-and-blended
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136m-roads-along-a-curve
        - p6-ft-j136g-ground-in-many-tiles
---

A small add-on that opens a cluster in Blender and shows it much as the engine draws it (Blender is preferred, and
near enough will do; the user's, 2026-12-27).

<!--more-->

The third step of the [terrain design](../../../terrain.md): [how it is installed and
used](../../../terrain.md#ground-made-in-blender).

- **The add-on** is `source/tools/blender/addons/jettison_ground.py`, with a panel of its own in the 3D view: open, a map of the
  clusters round this one, a button a material to paint, sculpt, add a material, and save.
- **A cluster opens** as a grid of its heights with a mask a material, its neighbours round it, coarser and not to be picked: 0.6 s for one of
  the sample's, 2.7 s for one of a million points, on a machine in use.
- **The view** is the `ground` program's blend in nodes: the terrain's rules, the three strongest, relief, and two projections where it is
  steep. Its textures come out of their KTX2 files by the `ktx` tool, at 1024, once.
- **A save** writes the files that differ and no others, each whole before any is replaced, and the samples of a join to every file that has
  them. A copy goes to the tree a running cook watches, for a sample whose source a build stages.
- **The suite**, `blender_ground` in CTest, runs Blender with no window over a copy of the sample's hills.

**Decided** ([rendering](../../../decisions.md#rendering)): the blend is the game's own, line for line, and not Blender's box projection; what a
save refuses and what it only warns of. Roads and their formula went to [J136m](p6-ft-j136m-roads-along-a-curve.md) and the
tint of density to [J136b](../../01-to-do/rendering/p6-ft-j136b-plants-by-the-thousand.md), whose data they show.

**Met:**

- Each of the sample's clusters, opened and saved, leaves every file the same to the byte and unwritten (`blender_ground`).
- A sample on a join, and one at the corner of four, is written to all the files that have it, and nothing else in them changes.
- A save that fails part way leaves every file as it was and the paint in Blender.
- The hills from four places, in Blender and in the game, have the same edges between materials.
- Tarmac painted and a mound raised in Blender showed in the running game within 2 and 4 seconds of their saves.

**Used by hand** by the user on 2026-12-27: they painted with the brushes, and laid a road and saved it. They could not find the live view, so **Show in Game** starts it with one
button. The tests cannot run a brush, since Blender without a window has none, and change the paint and the points themselves.
