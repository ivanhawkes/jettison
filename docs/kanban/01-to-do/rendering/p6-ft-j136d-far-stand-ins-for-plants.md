---
title: 'Far stand-ins for plants'
description: 'A far tree as voxels or pictures'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136b-plants-by-the-thousand
    references:
        - p6-ep-j136-ground-plants-and-water
---

A tree far off drawn by something cheaper than its triangles, and a wood further off with no record a tree.

<!--more-->

## What others do

Toni Macaroni's Chlorophyll Engine, a hand-written one for dense forests, is said to draw 3 to 10 million trees with no
pictures at all: levels of detail by cluster near, voxels further off, and at the edge of the view proxies that keep nothing
an instance. Its author's figure is 130 frames a second at 1440p on an RTX 3080. There is no paper and no source, and all
of this is [by](https://wccftech.com/custom-forest-engine-delivers-stunning-visuals-at-130-fps-on-an-rtx-3080-at-1440p-without-hardware-ray-tracing/)
[journalists](https://gaming.hwupgrade.it/news/videogames/chlorophyll-engine-fa-paura-ai-tripla-a-10-milioni-di-alberi-su-15-km%C2%B2-con-una-grafica-pazzesca_162431.html).
Unreal's [Nanite Foliage](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-foliage), experimental, writes its
way down: a cluster becomes voxels of about a pixel where those err less than its triangles would, each with the spread of
its normals.

## What remains

- **Voxels or pictures** is settled first, by one tree cooked both ways. Voxels fit the hierarchy of
  [meshlets](../../../rendering.md#drawing-meshlets) there is, as its coarsest levels, where simplified leaves vanish; they need no change
  from one kind of drawing to another, and light and shadow take them as geometry. Pictures are the simpler, and are below.
- **A wood past some distance** is part of its cluster's [far model](../../../terrain.md#clusters), made by the cook: the crowns as one
  surface, coloured as the trees are, with no record a tree.
- **For pictures, the cook** draws a model from sides all round it into one texture: colour, normal, depth and what light comes
  through.
- **Drawing:** one quad a plant, mixing the nearest pictures, lit as any surface is and in the shadows.
- **The change** from the model to the picture by the dithered fade the levels of detail have.
- Any far model may use one, not plants alone.

**Done when** a wood on a hillside changes from models to pictures with nothing a viewer would notice, and its cost is
measured both ways.
