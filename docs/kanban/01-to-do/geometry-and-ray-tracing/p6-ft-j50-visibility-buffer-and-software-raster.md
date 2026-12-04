---
title: 'Visibility buffer and software raster'
description: 'A 64-bit visibility buffer, a compute raster'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j41-occlusion-culling
        - p6-ft-j49-temporal-foundation-glossy-reflections
    references: null
---

A visibility buffer and a compute raster for pixel-sized triangles.

<!--more-->

## What it is

A 64-bit visibility buffer where the device has 64-bit atomics, its material resolve, and a compute
raster for pixel-sized triangles.

**Needs:** J41, J49

**Touches:** —

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.
