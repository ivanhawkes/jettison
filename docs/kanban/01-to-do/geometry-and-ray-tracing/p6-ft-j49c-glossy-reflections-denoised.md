---
title: 'Glossy reflections, denoised'
description: 'Rough reflections on the frame history'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j49a-motion-history-and-temporal-aa
    references:
        - p6-ep-j49-temporal-foundation-glossy-reflections
---

Reflections by rays above J47's roughness cut-off, steadied on J49a's history.

<!--more-->

## What remains

A ray a pixel drawn from the surface's lobe, turned by the frame's number, for roughness past what one sharp ray
stands for; the history followed by where the reflection is, not where the surface is; and a filter wider
the rougher the surface. FidelityFX v1.1.4's reflection denoiser is the first candidate, on the terms of
[J49b](../../03-done/geometry-and-ray-tracing/p6-ft-j49b-soft-sun-shadows-denoised.md). The cost at 1440p on both cards decides where the new cut-off is.

## Exit criterion

The reflections bench's wall, which grows rougher to its right, has the room in it to the new cut-off with
no noise in a still frame and no line where it ends; a moving thing's reflection does not trail it.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
