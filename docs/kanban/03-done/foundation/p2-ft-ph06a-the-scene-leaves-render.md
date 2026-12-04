---
title: 'The scene leaves `render`'
description: 'Phase 6a'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph06-star-systems-and-galaxy
---

Phase 6a, the scene leaves `render`.

<!--more-->

## Work

Done 2026-11-11. `IRenderer.h` is the renderer the engine sees (the window, the frame of a scene,
the UI, the frame's cost) and `CreateRenderer` the Vulkan backend behind it, its headers private
under `render/src/vulkan` and Vulkan a private library. The scene is `engine/scene`: its components,
its file, `SceneUpdateSystem` and the camera rigs, naming no device. The file is version 2, read and
written through `YamlArchive` with one check shared by the loader and the writer, every path in it
virtual; `serialise` learnt `std::optional` fields. Models are a resource keyed on their paths
(`ModelCache`), retired after the frames in flight rather than behind an idle device; a model's rig
is a resource of its own, read from the glTF file by `animation`, which moved to the World tier,
below `scene`.

## Exit criterion

Met: `Application` holds `Render::IRenderer` alone and includes no Vulkan header; the sample and
orbit scenes render as before (the Fox posed once its rig is in), and the smoke test, unchanged,
passes both under validation.
