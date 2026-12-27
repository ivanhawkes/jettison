---
title: 'Far stand-ins for plants'
description: 'A far tree as voxels or pictures'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j173-trees-from-parts
    references:
        - p6-ep-j136-ground-plants-and-water
---

A tree far off drawn by something cheaper than its triangles, and a wood further off with no record a tree.

<!--more-->

## What remains

- **Voxels or pictures** is settled first, by one tree cooked both ways ([what others do](../../../trees.md#the-technique)). Voxels fit the hierarchy of
  [meshlets](../../../rendering.md#drawing-meshlets) there is, as its coarsest levels, where simplified leaves vanish; they need no change
  from one kind of drawing to another, and light and shadow take them as geometry. Pictures are the simpler, and are below.
- **A wood past some distance** is part of its cluster's [far model](../../../terrain.md#clusters), made by the cook: the crowns as one
  surface, coloured as the trees are, with no record a tree.
- **For pictures, the cook** draws a model from sides all round it into one texture: colour, normal, depth and what light comes
  through.
- **Drawing:** one quad a plant, mixing the nearest pictures, lit as any surface is and in the shadows.
- **The change** from the model to the picture by the dithered fade the levels of detail have.
- Any far model may use one, not plants alone.

- **The budget,** at 2560x1440 on the RTX 5060 Ti: 2.5 ms from 30 m up at the edge of the sample's wood of a thousand, prepass, opaque and shadows together. It
  [is 10.3 of the first two](../../../rendering.md#trees), nearly all of it trees far off.

**Done when** a wood on a hillside changes from models to pictures with nothing a viewer would notice, within that budget, and its cost is
measured both ways.
