---
title: 'An emissive scale per draw'
description: 'For Manifest''s nozzle glow'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

An emissive scale per draw, J27's row, for Manifest's nozzle glow: a mesh's `emissiveScale`
(`Scene::MeshComponent`; rgb a tint, a a scale on the intensity, all one by default, written only
where set, a negative one refused) multiplies its material's emissive parameter (`mesh`,
`mesh_triplanar` and `glass` their `emissive`, `planet` its cities' lights, `unlit` its colour),
carried in the instance buffer beside the transform (`GpuInstance`, 96 bytes), so draws differing in
it stay one instanced draw and no material or model is made per value. Three boxes of one shape at
three glows drew in one draw of 36 triangles on lavapipe; the render suite batches two scales as one
draw with each instance its own, the scene suite round-trips it; thirteen views at 0 pixels, the
smoke test passing ([rendering](../../../rendering.md#a-draws-own-glow),
[decisions](../../../decisions.md#rendering))

<!--more-->
