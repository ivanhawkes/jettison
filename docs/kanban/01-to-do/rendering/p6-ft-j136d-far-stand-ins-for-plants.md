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

## What was built

**Pictures, and not voxels.** The rule was the cost over ten thousand trees from 45 m up, on 2026-12-28 on the RTX 5060 Ti at 2560x1440: pictures if they were 1.5 ms cheaper than the far mesh cut twice as
coarsely. They were 6.1 cheaper as first tried, and are 4.7 as built: 5.8 ms of prepass and opaque against 10.5, and 15.1 for the mesh as it was. Voxels are an estimate, as none were built.

- The cook draws a tree from 256 sides into two textures, and the view draws one square a tree past 36 to 47 m, lit, shadowed and swayed as the tree is.
- How they work, how near they are to the whole trees and every measurement are in [rendering](../../../rendering.md#pictures-of-trees).

## The budget

2.5 ms of prepass, opaque and shadows over the same view with no trees, for a thousand trees that are all past the swap. **It is not met: they take 3.0.** They took 2.05 as first tried, from pictures of means, which
drew far trees as a flat dark band. The wood from its edge, 30 m up, is 6.7 over and not within it: the most of that is near trees, which are
[J173](../../03-done/rendering/p2-ft-j173-trees-from-parts.md)'s.

## What remains

- **The last 0.5 ms.** The sun's rays are 1.6 of the 3.0, one for each lit pixel.
- **A wood past some distance** is part of its cluster's [far model](../../../terrain.md#clusters), made by the cook: the crowns as one
  surface, coloured as the trees are, with no record a tree. Ten thousand trees take the CPU 8 ms a frame, and only this takes that away.
- **The furthest trees are 6% too bright,** a few hundred metres off and seen from above.
- Any far model may use pictures, not trees alone: the cook draws them for a tree only.

**Done when** a wood on a hillside changes from models to pictures with nothing a viewer would notice, within that budget, and its cost is
measured with pictures and with the far mesh.
