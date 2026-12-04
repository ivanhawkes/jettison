---
title: 'The deform pass'
description: 'A compute pass; rigs with several meshes'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

The deform pass and rigs with several meshes, J51, placed by the user the same day: a compute pass,
`deform`, the frame's first, poses each skinned draw's vertices by its joints, up to eight a vertex,
into its share of the frame's deformed vertices (`Render::GpuDeformedVertex`, a position and a
normal of three floats each at the model's vertex indices, one buffer a frame in flight, a pass-list
buffer the cascades, the prepass and the opaque pass read in their vertex stages), and `mesh.vert`
reads its draw's there instead of skinning; the model's vertices are read by address, its joint
palette moved to the compute stage. A rig has several mesh nodes, each with a skin of its own or
none (`Animation::RigMesh`, `Rig::EvaluatePose` writing a `MeshPose` each into
`SkeletonComponent::meshes`), and a model file is a `Render::Model` for each mesh a node draws
(`Render::ModelSet`), each mesh node a draw of its own, keyed across frames by entity and node;
`GetFrameStats` reports the draws deformed, their vertices and the buffers' bytes, printed by the
Renderer panel and `--benchmark`. The generated figure (`models/characters/figure.glb`: a body and a
head skinned by skins of their own, a visor on the neck's node, a sway clip) and
`scene/figures.yaml`, ten of it. Exit criterion as met: the eighteen reference views unchanged to
the pixel, the skinned `models` among them; a new `figures` view; the smoke test passing on lavapipe
with synchronisation validation clean; the pass at 0.028 ms for ten figures (20 draws, 86,440
vertices) on the RTX 5060 Ti at 1920 × 1080, holding 6 MiB; the animation suite poses three mesh
nodes with their own skins, the render suite reads the figure as three models and plans their deform
ranges. The budget's criterion moved to
[J43](../../../dense-geometry-and-ray-tracing.md#j43-streaming) ([the deform
pass](../../../rendering.md#the-deform-pass), [decisions](../../../decisions.md#rendering))

<!--more-->
