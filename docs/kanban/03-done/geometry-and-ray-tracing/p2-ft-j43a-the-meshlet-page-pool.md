---
title: 'The meshlet page pool'
description: 'J43''s first step: one pool, residency in the cut'
date: '2026-11-30'
author: Ivan Hawkes
params:
    completionDate: '2026-11-30'
    due: null
    dependencies: null
    references:
        - p6-ep-j43-geometry-streaming
---

The meshlet page pool and residency in the cut, J43's first step of five: every model's meshlet
pages in one buffer of 1,024 slots of `kMeshletSlotBytes` (`MeshletPagePool`), handed out lowest
first and placed through one staging copy, each model's meshlet buffer holding its tables and a page
table of its slots' addresses (`PackMeshlets`, the mesh stage reading a draw's page through it);
each group's entry a resident flag (`MarkResidentGroups`: its meshlets' pages in, and every coarser
group its simplified meshlets went into resident too), which `meshlet_cull.glsl`'s cut takes, a
group refining only where resident, so the cut stays whole with pages out; the tree not walked
([decided](../../../decisions.md#rendering)). Every page is still loaded with its model. Exit
criterion as met: the 23 reference views unchanged to the pixel on lavapipe; the meshlet check clean
in the smoke test on lavapipe and the RTX 5060 Ti (40 frames and 7,840 instances on lavapipe),
validation clean; the render suite cuts the cooked asteroid with pages out at random 40 times, each
cut whole with every meshlet drawn on a resident page, and with only the coarsest group in, that
group ([the meshlet page pool](../../../rendering.md#the-meshlet-page-pool), [culling
meshlets](../../../rendering.md#culling-meshlets))

<!--more-->
