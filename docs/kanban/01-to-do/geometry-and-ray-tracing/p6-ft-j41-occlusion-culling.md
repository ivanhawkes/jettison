---
title: 'Occlusion culling'
description: 'Two passes against a depth pyramid'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j40-gpu-culling-and-mesh-shader-drawing
    references: null
---

Occlusion culling in two passes against a depth pyramid.

<!--more-->

## What it is

Two passes against a depth pyramid; scope says In.

**Needs:** J40

**Touches:** —

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.
