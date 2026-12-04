---
title: 'Meshlet cuts cross-faded'
description: 'J71b''s second half'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references:
        - p6-ep-j71-fades-for-what-loads-late
---

Meshlet cuts cross-faded, J71b's second half.

<!--more-->

A model drawn by meshlets whose cut changes as its pages are placed cross-fades from the cut before
over `fade_in`'s time, a model at a time: `MeshletResidency` marks each group resident now
(`error.y`) and before the change (`error.z`, `ResidentGroups`), and holds the pages placed during a
fade out of the tables, and from eviction while wanted, till `Settle`, which
`MeshletStreamer::Stream` calls when the fade is done (`Model::m_meshletFade`); the task stage keeps
a meshlet in either cut in the camera's view and hands on which (`meshlet_cull.glsl`'s
`MeshletVisibleCuts`, the CPU reference's `MeshletInstance::cutBefore`), and the mesh stage draws
the new cut alone below the share come in (`GpuInstance::cutFade`, in `unused`'s place) and the old
cut alone above it. A page evicted leaves both cuts at once, a cascade draws the new cut, a draw
whose materials do not fade takes it whole, and a fade is not counted as streaming, which holds a
fixed-step run's clock. Exit criterion as met: the render suite's streaming test finds the old and
new cuts marked, both drawn by the camera's view, the next pages waiting and starting the next fade,
and the cut coming to the whole one; the smoke test's meshlet check agrees over 7,448 instances with
pages streamed and evicted; `fade-in` recorded again, 245 pixels on the asteroid moved as its pages
now cross-fade, no hole; the other 48 views unchanged to the pixel. **Left**
([J71](../../00-epics/rendering/p6-ep-j71-fades-for-what-loads-late.md)): a finer mip cross-faded
once J79 streams them
