---
title: 'Roads along a curve'
description: 'The ground rises to meet the road'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136f-ground-painted-and-blended
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136q-ground-made-in-blender
        - p3-ft-j152-wheeled-vehicles
        - p3-ft-j156-navigation-meshes
---

A road drawn as a curve in Blender, the ground raised or cut evenly between its nodes (asked for by the user, who
praised it most in CRYENGINE, 2026-12-27).

<!--more-->

The [design](../../../terrain.md#roads) is there. Nothing is done at run time: the cook changes the heights and the
paint, so what is drawn, stood on and painted agree.

## What remains

- **A road file,** text under `defs/`, which a server reads too: nodes with place, width, bank and shoulder, the
  road's materials, the steepest grade and bank allowed.
- **Heights** in the cook, before the field is cut: the road's across its width, even between nodes, falling away over
  the shoulder. The source heights are never changed.
- **Paint:** the road's material and the shoulder's, over what was painted.
- **Lines and ruts along the curve,** by an image of how far along and across, only for tiles with a road. To be tried
  first, against decals.
- **Junctions** at a shared node; heights that overlap mixed by nearness.
- **Bridges and tunnels:** a stretch that leaves the ground alone.
- **Warnings** of too steep a grade or bank, naming the node.
- **In Blender,** in the [add-on there is](../../../terrain.md#ground-made-in-blender): the roads opened as curves and saved
  as text; width, bank, shoulder and bridge in the panel; a node set down on the ground, and the heights shown as it is
  dragged, by the same formula as the cook's, held to it within a millimetre by a test. The heights saved are without the road.

A game may read the file as a graph for its drivers. Nothing is built for that until one asks.

**Done when** the rover drives a banked road with a junction and a bridge across the sample's hills, its lines
unbroken over a join, and moving a node puts the ground back where the road was.
