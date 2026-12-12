---
title: 'Sorted and soft particles'
description: 'Sorting, soft edges and tinted shadows'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

What transparent draws and particles still lack.

<!--more-->

## What remains

- Particles sorted within an emitter, on the GPU, for a smoky emitter seen through itself.
- Soft particles where they meet a surface, which want the depth the opaque pass is still writing,
  so a render-graph node of their own after it. The transparent draws are recorded inside `opaque`
  but in a frame that refracts, where they are such a node already
  ([refraction](../../../rendering-effects.md#refraction), J74d's).
- A transparent surface's tinted shadow, which the sun's depth-only cascades cannot hold.

**Feature doc:** [transparency, particles and post-processing](../../../rendering-effects.md).
