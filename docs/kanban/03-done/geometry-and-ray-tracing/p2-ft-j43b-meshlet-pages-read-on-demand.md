---
title: 'Meshlet pages read on demand'
description: 'J43''s second step'
date: '2026-11-30'
author: Ivan Hawkes
params:
    completionDate: '2026-11-30'
    due: null
    dependencies: null
    references:
        - p6-ep-j43-geometry-streaming
---

Meshlet pages read on demand, J43's second step of five: a model loads with its pinned pages alone,
those holding a meshlet of a group simplified no further, and the rest are read as the view wants
them (`MeshletStreamer`, `MeshletResidency`).

<!--more-->

The task stage stamps each page of a refining group as used and each group it wants (`MeshletWants`,
`WriteMeshletFeedback` on the CPU) in the model's buffer, copied out at the frame's end and read
after its fence; a wanted group's pages and those of the coarser groups it waits on are read whole
or not at all ([decided](../../../decisions.md#rendering)) by range on the I/O worker
(`DecodeMeshletPage` from a page's bytes alone), placed in free slots or the least recently used
unused ones', and copied in with page table entries and group tables first in the frame's commands;
`IRenderer::Streaming` holds a fixed-step run's clocks and screenshot; `--meshlet-pool <slots>`
sizes the pool. Exit criterion as met: a flight through the asteroid field in a pool of 20 slots, of
the 33 it uses, evicts 9 pages and ends on the frame drawn with the default pool, to the pixel, on
lavapipe (the reference views `field-flight` and `field-flight-pool`) and offscreen on the RTX 5060
Ti; the 25 reference views unchanged; the meshlet check clean in the smoke test on both (7,644
instances on lavapipe), validation clean, and the flight drawn in a window on the 5060 Ti; the
render suite streams the cooked asteroids with the CPU's feedback, to the whole cut, and in pools
too small for both halves of the large one, each half whole in turn, with the reading settling
([streaming meshlets](../../../rendering.md#streaming-meshlets))
