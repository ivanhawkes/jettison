---
title: 'Merged trees let too much light in'
description: 'The mesh rays meet has too few leaves'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references:
        - p2-ft-j173-trees-from-parts
        - p6-ft-j136d-far-stand-ins-for-plants
---

The one mesh a tree is to rays and far off had two thirds of the tree's leaves by area, so a wood's shade was too light.

<!--more-->

The beech has 219 m² of leaves, and its merged mesh had 149. In Cycles a wood of the merged ones has 2.3 times the light within of a wood of the real
([how a wood is lit](../../../forest-light.md#why-it-looks-as-it-does)).

## As built

- **`scripts/make-tree-models.py`** works out how much larger a kept leaf has to be from the areas themselves (`Shape.leaf_area`), for each branch, and refuses a tree out by more than a tenth. For the beech, 2.7 to 2.8 times;
  218.9 m² near and far.
- **The cook** ([`Tree.cpp`](../../../../source/engine/geometry/src/Tree.cpp)) warns of a tree from any tool whose far meshes do not cover what they stand for, by how much, and by what its leaves should be larger.
- **The swap** to [pictures](../../../rendering.md#pictures-of-trees) goes by the merged leaves' size on the screen, so its bounds went up with that, 4 to 4.7 pixels and 3 to 3.5, and it is where it was: 36 to 47 m at 1440p.
  Left alone, it was further off, and the edge's opaque pass cost 1.6 ms more.
- **Where the mesh is what is seen,** with `--no-meshlets`, the nearest leaves are large, as they were, and a crown is as full as the parts'.

**Met:** the area is the tree's to a hundredth. The change from parts to pictures shows no jump. Occlusion by its rays took 5.12 ms in the wood for 5.09. The sun's are part of the opaque pass, which
is 0.3 ms more there with [J177](p4-ft-j177-a-woods-own-light.md)'s work in it too.
