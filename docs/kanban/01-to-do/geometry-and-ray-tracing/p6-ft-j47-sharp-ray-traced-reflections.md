---
title: 'Sharp ray-traced reflections'
description: 'One ray a pixel below a roughness cut-off'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j44-ray-traced-sun-shadows
    references: null
---

Sharp reflections by one ray a pixel, below a roughness cut-off.

<!--more-->

## What it is

One ray a pixel below a roughness cut-off, hits shaded by the sun, the environment and emission; the
environment cube otherwise.

**Needs:** J44

**Touches:** —

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.
