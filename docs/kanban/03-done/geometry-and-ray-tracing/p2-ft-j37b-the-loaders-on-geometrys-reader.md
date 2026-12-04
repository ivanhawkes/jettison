---
title: 'The loaders on geometry''s reader'
description: 'J37''s second sub-phase'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references:
        - p6-ep-j37-geometry-the-cook-and-levels-of-detail
---

The loaders on `geometry`'s reader, J37's second sub-phase.

<!--more-->

`Animation::ModelFile` is now `Geometry::GltfFile`, so the rig and render's geometry read cooked
files (their compressed views decoded, their quantised attributes read through fastgltf's
normalisation); render's model takes its levels of detail and their errors from the mesh's
primitives, the coarser levels sharing the finest's vertices and materials, and logs a warning
naming `jettison_cook` for a file that was not cooked; a base colour named through
`KHR_texture_basisu` is read as KTX 2 by `Texture`'s reader, any other through stb_image as before.
Exit criterion as met for this part: the animation suite cooks the arm and reads back its nodes,
joints, inverse binds, clip times and values and skin poses at three times to the bit; render's
suite finds the cooked arm's and crate's levels with their errors and bounds, and a KTX 2 base
colour in a GLB decoded as `DecodeKtx2` decodes it; the smoke test and the 13 reference views
unchanged ([the cooked model](../../../rendering.md#the-cooked-model))
