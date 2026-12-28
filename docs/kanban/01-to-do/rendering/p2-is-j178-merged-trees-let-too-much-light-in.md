---
title: 'Merged trees let too much light in'
description: 'The mesh rays meet has too few leaves'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j173-trees-from-parts
        - p6-ft-j136d-far-stand-ins-for-plants
---

The one mesh a tree is to rays and far off has two thirds of the tree's leaves by area, so a wood's shade is too light.

<!--more-->

The beech has 219 m² of leaves, and its merged mesh 149. In Cycles a wood of the merged ones has 2.3 times the light within of a wood of the real
([how a wood is lit](../../../forest-light.md#why-it-looks-as-it-does)).

## What remains

- **`LEAF_LEVELS`** in `scripts/make-tree-models.py` has a leaf far off 2.3 times as large, one in six kept. 2.8 times brought Cycles to within 1% of the real leaves within.
- **The script says both areas,** and refuses a tree whose merged mesh is out by more than a tenth.
- **The cost of a ray** through it, before and after: larger leaves are met sooner, and their boxes overlap more.
- **How it looks far off,** which is the same mesh, and where it takes over from the parts, which its leaves' size decides. [J136d](p6-ft-j136d-far-stand-ins-for-plants.md) is at work on that.

**Done when** the merged mesh has the tree's leaf area to a tenth, the change from parts to it shows no jump in how full the crown is, and the occlusion and sun's rays are timed again.
