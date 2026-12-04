---
title: 'The geometry budget''s default measured'
description: 'J43''s last step; streaming done'
date: '2026-11-30'
author: Ivan Hawkes
params:
    completionDate: '2026-11-30'
    due: null
    dependencies: null
    references:
        - p6-ep-j43-geometry-streaming
---

The default measured, J43's last step of five, and with it J43, streaming, done: the geometry
budget's default, 1 GiB, kept, measured on the RTX 5060 Ti in Release, where the benchmark scene
(the station kit in 10,000 rocks) holds at most 130.8 MiB, 128 of it the page pool, of whose 1,019
slots it uses 43, and 4.1 MiB with meshlets forced off ([the
default](../../../rendering.md#the-geometry-budget)); the smoke test in 6 MiB with a pool of 8
slots, failing where the meshlet path is on and no page was evicted. That budget found two ways a
model fell back to the indexed path for good: streamed pages in use kept a model's pinned pages out,
and a reload's retired slots, waiting out the frames in flight, filled the pool as the new models
uploaded; pinned pages now evict streamed ones, in use or not, the evicted models' group tables
copied in first, and an upload frees what is retired once the device is idle
([decided](../../../decisions.md#rendering)). Exit criterion as met: the smoke test on lavapipe and
offscreen on the RTX 5060 Ti in that budget, the field evicting pages and the orbit scene giving up
finer levels, every rock drawn by meshlets, validation clean; pools of 6 to 9 slots the same on
both; the 27 reference views unchanged to the pixel; the render suite's new case gives a model's
pinned pages the slots of another's streamed pages in use, the first model's cut whole and coarser
([the meshlet page pool](../../../rendering.md#the-meshlet-page-pool))

<!--more-->
