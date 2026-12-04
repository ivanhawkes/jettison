---
title: 'The overflow order'
description: 'J43''s fourth step'
date: '2026-11-30'
author: Ivan Hawkes
params:
    completionDate: '2026-11-30'
    due: null
    dependencies: null
    references:
        - p6-ep-j43-geometry-streaming
---

The overflow order, J43's fourth step of five: the geometry budget's fixed share
(`ModelCache::FixedBytes`, with the deformed vertices) holds before the finer levels, which give way
to it wanted or not (`PlanLevels`, the most loaded first); a skinned draw deforms only its level's
vertices (`Model::DrawnVertices`), and past what the budget leaves the deformed vertices, the
farthest draws deform coarser levels, then are drawn at rest (`PlanDeforms`, `DeformGiveWay`), each
model's change logged and counted in `FrameStats`, the Renderer panel and `--benchmark`; the
deformed buffers capped at that room; a fixed share past the budget logged as an error and shown in
the panel. The ray-tracing steps wait for J42. Exit criterion as met: the ten generated figures from
3 m (20 skinned draws, now 13,694 vertices deformed at 1 GiB where every level's 86,440 were) give
up their finer levels at 0.5 MiB, deforming their coarsest, and at 0.35, 0.3 and 0.25 MiB also draw
the farthest at rest, 6, 11 and 12 of the 20, each step logged and the total within the budget; at
0.18 MiB, less than the fixed share's 0.19, every one at rest and the error logged; the new
reference view `figures-budget` (0.3 MiB) the same within the fuzz on lavapipe and offscreen on the
RTX 5060 Ti; the other 26 reference views unchanged to the pixel; the render suite gives way in the
order under every room, and the geometry suite sheds wanted levels over the budget ([the geometry
budget](../../../rendering.md#the-geometry-budget), [decisions](../../../decisions.md#rendering))

<!--more-->
