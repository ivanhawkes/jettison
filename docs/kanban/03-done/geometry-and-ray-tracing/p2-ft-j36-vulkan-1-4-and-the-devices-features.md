---
title: 'Vulkan 1.4 and the device''s features'
description: 'A 1.3 device refused with its reason'
date: '2026-11-27'
author: Ivan Hawkes
params:
    completionDate: '2026-11-27'
    due: null
    dependencies: null
    references: null
---

Vulkan 1.4 and the device's capabilities, J36.

<!--more-->

`kApiVersion` at 1.4, a 1.3 device refused with its reason (`ApiVersionUnsuitable`); one table of
the optional features and limits (mesh and task shaders, ray queries, acceleration structures, the
cluster extension, 64-bit atomics, indirect draws, `bufferDeviceAddress`, descriptor indexing,
`samplerFilterMinmax`) read once and logged, each path switched off by `--no-meshlets`,
`--no-ray-tracing`, `--no-mega-geometry` or `render.meshlets`, `render.rayTracing`,
`render.megaGeometry`; no path uses it yet. The table logged on lavapipe matches the documented
facts; the RTX 5060 Ti was not run
([rendering](../../../rendering.md#the-device-and-its-capabilities))
