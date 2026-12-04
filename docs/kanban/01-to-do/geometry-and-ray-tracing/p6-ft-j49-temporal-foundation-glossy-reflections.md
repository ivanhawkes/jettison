---
title: 'Temporal foundation, glossy reflections'
description: 'Motion vectors, history, denoisers, TAA'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j47-sharp-ray-traced-reflections
    references: null
---

The temporal foundation, and glossy reflections and soft shadows on it.

<!--more-->

## What it is

Motion vectors, a frame history and FidelityFX v1.1.4's denoisers (MIT); glossy reflections and soft
shadows on them; temporal AA replacing MSAA.

**Needs:** J47

**Touches:** —

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.
