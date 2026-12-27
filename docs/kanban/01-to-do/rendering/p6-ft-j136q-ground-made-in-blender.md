---
title: 'Ground made in Blender'
description: 'Paint, heights and roads, near as drawn'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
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

What was [tried](../../../terrain.md#making-it): eight materials with the blend by relief drew in 0.4 s at 720p, from
an add-on's nodes alone. The textures were small and made up; real ones are to be tried first.

## What remains

- **One add-on** in `source/tools/blender/addons`, beside the one there.
- **Open:** a cluster's heights as a grid, its masks as images to paint, its roads as curves, from the terrain file.
  The neighbours show coarser and cannot be edited.
- **A material** it makes: the same masks, relief, three strongest and metres a repeat. Density shows as a tint.
- **Roads:** width, bank, shoulder and bridge in a panel, a node set down on the ground, and the heights shown as the
  node is dragged. The same short formula as the cook's, held to it by a test.
- **Save:** heights in 16 bits, without the road in them; masks; roads as text; and a shared edge in both files.
- **The live view** is the watch and the hot reload there are, the game open beside Blender: about a second for paint
  with quick settings, two for heights, to be measured. Its collision follows when the world starts again.

**Done when** the sample's hills, paint and road have been changed in Blender alone, a file opened and saved unchanged
is the same to the byte, the formula matches the cook's to a millimetre, and the user finds the view near enough to
paint by.
