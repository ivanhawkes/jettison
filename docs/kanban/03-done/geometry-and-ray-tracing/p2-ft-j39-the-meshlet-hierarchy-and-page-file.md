---
title: 'The meshlet hierarchy and page file'
description: 'The cooked meshlet hierarchy and its pages'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

The meshlet hierarchy, cooked, and its page file, J39, placed by the user the same day.

<!--more-->

`Geometry::CookMeshlets` cuts each static primitive of a cooked model's finest level into meshlets
with meshoptimizer v1.3's `clusterlod.h` (its demo header, MIT), vertices where the mesh's other
primitives meet it locked, a tree of 8 children over each depth's groups; `<name>.meshlets` beside
the GLB, written before it with its cook key, the meshlets' vertices in every attribute as the GLB
stores them and their triangles as byte indices, in pages that decode to at most 128 KiB, encoded by
meshoptimizer's vertex and meshlet codecs; `ReadMeshletFile` checks every count, index and range
before it allocates, and `DecodeMeshletPage` every decoded triangle; the cook's `meshlets` settings
and `kCookVersion` 5. The size, 128 vertices and 128 triangles, chosen over 64 and 124 and 128 and
256 by the fill of the dense test meshes' meshlets (99% against 74 to 82%), its GPU timing left to
J40, which draws them. Exit criterion as met: the geometry suite finds every cut of a closed rock
closed and coarser as its threshold grows, two primitives joined at every pair of cuts, errors that
never shrink towards a root, the file the same bytes twice and read back as written, and malformed
files refused; the cook suite finds the page file beside its GLB with its key and the same bytes
twice ([the meshlet page file](../../../rendering.md#the-meshlet-page-file))
