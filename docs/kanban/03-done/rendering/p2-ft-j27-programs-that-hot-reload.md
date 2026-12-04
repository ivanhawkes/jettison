---
title: 'Programs that hot-reload'
description: 'A changed SPIR-V rebuilds its pipelines'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

Programs that hot-reload, J27's row: a program's SPIR-V changed on the disk, or a mod's now
shadowing it or gone, builds again every pipeline of that program and no other, between frames
(`PipelineCache::ReloadChanged`, a file read only once two polls in a row find its size and time the
same, so a file glslc is still writing is never read; the shell's `render.reload` on the resources'
500 ms poll, development builds and never with `--frame-step`, `IRenderer::ReloadChangedPrograms`),
replaced together once all build and the old ones destroyed after the device is idle; holders bind
through a `PipelineRef` on the cache's slot. A file that is not SPIR-V, has no `main` for its stage
(`ProgramFiles`), or does not build keeps the program's pipelines, logged once naming the file.
SPIR-V, not GLSL: a developer rebuilds (`cmake --build`). The render suite names only the changed
program, only once it has settled and never while it keeps changing, and refuses a broken file once;
on lavapipe the output program swapped for an inverted one inverts the frame and garbage after it
keeps it; the reference views and the smoke test unchanged
([rendering](../../../rendering.md#programs-reloaded))

<!--more-->
