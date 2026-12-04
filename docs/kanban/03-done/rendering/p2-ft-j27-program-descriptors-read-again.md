---
title: 'Program descriptors read again'
description: 'A changed program.yaml rebuilds its pipelines'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references: null
---

A program's descriptor read again, J27's row.

<!--more-->

A program's `shaders/<name>.program.yaml` changed on the disk, or a mod's now shadowing it or gone,
is read again as its SPIR-V is: `ProgramFiles` records it as it reads it (`ReadDescriptor`, in an
instance of the material cache's own, so `TakeChanged` gives descriptors alone) and gives a change
once it has settled, polled where `IRenderer::ReloadChangedPrograms` already runs
(`MaterialCache::ReloadChangedPrograms`). The program's definition, defaults and pipelines are
replaced where they are, so the default program's pointer stays valid, and a program revision moves
every named material to resolve again on its next use; the models' own take the default program's as
it is each frame. A descriptor that is refused leaves the program as it was, logged once naming the
file; a material the new one cannot draw (a parameter gone, one out of the new range) falls back,
logged once. Nothing is destroyed on the spot: the pipelines are the cache's and the textures a
material lets go of wait in the retired queue. Exit criterion as met: the render suite gives a
changed descriptor once it has settled, as a mod's one over the base's, and refuses a missing one;
on lavapipe a refused descriptor changes nothing, one without the variant a material takes makes it
fall back, and the original draws it again ([rendering](../../../rendering.md#programs-reloaded))
