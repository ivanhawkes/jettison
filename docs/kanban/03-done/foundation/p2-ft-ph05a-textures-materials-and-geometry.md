---
title: 'Textures, materials and geometry'
description: 'Phase 5a'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph05-space-rendering
---

Phase 5a, textures, materials and geometry.

<!--more-->

## Work

Done 2026-11-11. KTX2 through `ktx_read` with BasisU transcoding (UASTC and ETC1S, to BC7 where the
device has it and RGBA8 where not), as a `resource` loader with a GPU `finish` and a `retire` that
frees a replaced image once no frame in flight reads it; stb_image and CPU mip generation, filtered
in linear light, for development textures; the material system as data (`render/Material.h`: a
material file names a program and sets its parameters, texture slots and time-driven parameters; a
program descriptor beside its SPIR-V says what it takes); ico and cube spheres, rings and cylinders;
a triplanar program built from the mesh shaders with a define. KTX-Software stays on v4.4.2 (see
[decided](../../../decisions.md)).

## Exit criterion

Met: `materials/hull.material.yaml` names `mesh_triplanar` and two KTX2 textures, loads through the
VFS and the resource manager, and draws on the station in `orbit.yaml`; `panels.material.yaml` draws
the same texture through texture coordinates in the sample scene. A texture rewritten on disk
reloads through the resource manager in the render suite, and the smoke test's reload stage reloads
every texture and material on the GPU, with validation and synchronization validation, in both
scenes.
