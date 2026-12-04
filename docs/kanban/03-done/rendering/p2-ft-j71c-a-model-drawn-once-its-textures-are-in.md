---
title: 'A model drawn once its textures are in'
description: 'Models wait for their textures, then fade in'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references:
        - p6-ep-j71-fades-for-what-loads-late
---

A model drawn once its textures are in, J71c's first half.

<!--more-->

`ModelCache::Resolve` gives a model file's meshes only once the library materials its primitives
bind and their textures have loaded or failed (`MaterialCache::Prefetch`, as the scene's prefetch
waits on), held once a file (`FileModel::materialsSettled`), so a model that loads late fades in
whole by J71a's fade rather than drawing its own materials and then snapping to the library's; a
cross-fade between the two, as the roadmap first had it, would have drawn each primitive twice for
the fade. `MaterialCache::RegisterLoaders` is public, for a test of what loads through it. Exit
criterion as met: the render suite's model cache test finds a model loaded but not drawn while its
materials load, then drawn; the 48 reference views unchanged to the pixel. **Left**
([J71](../../00-epics/rendering/p6-ep-j71-fades-for-what-loads-late.md)): a finer mip cross-faded
once J79 streams them
