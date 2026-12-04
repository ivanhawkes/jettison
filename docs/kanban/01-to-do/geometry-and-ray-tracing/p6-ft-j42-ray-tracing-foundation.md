---
title: 'Ray-tracing foundation'
description: 'Acceleration structures built each frame'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j37e-levels-of-detail-for-model-files
        - p2-ft-j51-the-deform-pass
        - p2-ft-j68-bindless-textures
    references: null
---

The ray-tracing foundation: bottom-level structures per model and the top level each frame.

<!--more-->

## What it is

Bottom-level structures per model from one cooked level, the TLAS each frame in render space, the
build pass, refits from [J51](../../03-done/characters/p2-ft-j51-the-deform-pass.md)'s deform pass,
hits' materials read through
[J68](../../03-done/geometry-and-ray-tracing/p2-ft-j68-bindless-textures.md)'s texture table.

**Needs:** J37, J51, J68

**Touches:** —

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.
