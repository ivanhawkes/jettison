---
title: 'The CPU-only build'
description: 'No ImGui, Vulkan or glslc needed'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

CPU-only build, for Manifest's H03 (1).

<!--more-->

**Exit criterion:** The engine configures without ImGui/Vulkan/glslc/sample assets, its CPU modules
and their suites build and pass, and the packer stays available. **Done** 2026-11-18:
`JETTISON_PRESENTATION` (ON by default) gates the presentation modules, the assets, Flotsam, Jetsam,
the render harness and the libraries only they use, replacing `PLUGIN_IMGUI`, which had returned
before the engine was defined; the `clang-cpu` preset refuses `find_package(Vulkan)`, and its fresh
configure fetched none of GLFW, FreeType, RmlUi, miniaudio, ImGui, stb, VMA or KTX, built in 720
steps and passed its 22 suites; the gate configures, builds and tests it. Splitting renderer
resources from example content moved to H05, where the sample's content leaves the engine.
