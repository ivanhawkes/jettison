---
title: 'The geometry module and cooked GLB'
description: 'J37''s first sub-phase; meshoptimizer pinned'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references:
        - p6-ep-j37-geometry-the-cook-and-levels-of-detail
---

The `geometry` module and the cooked GLB, J37's first sub-phase: meshoptimizer v1.3 (MIT) pinned,
`SYSTEM`, in the dependency probe; the Data tier's CPU module `geometry`, with `GltfFile` (a glTF
file read, cooked or not, its `EXT_meshopt_compression` views decoded into their fallback buffer,
its meshes' levels and cook key read from its extras) and `CookModel` (each mesh with normals and
MikkTSpace tangents where it lacks them, in vertex-cache and fetch order, its levels simplified from
the finest with locked borders as runs of primitives, its attributes quantised by
`KHR_mesh_quantization` and compressed; nodes, skins, clips, materials and images kept).
`EXT_meshopt_compression` rather than the plan's `KHR_`, and the extras on the mesh and the default
scene, because fastgltf 1.0.1 writes neither the other ([decided](../../../decisions.md#rendering)).
Exit criterion as met for this part: the geometry suite cooks a rock of 5,120 triangles into five
levels whose triangles halve and whose errors grow (0 to 0.0279 on 2 m), the same bytes twice and
different bytes for another key, its finest surface and bounds kept with normals and tangents
gained; the arm's nodes, skin matrices, clip times and values, joints, weights and image as they
were; the crate's two primitives with their materials in every level; an uncooked file one level of
error 0. The loaders do not read it yet (J37b), so no frame or pin moved ([the cooked
model](../../../rendering.md#the-cooked-model))

<!--more-->
