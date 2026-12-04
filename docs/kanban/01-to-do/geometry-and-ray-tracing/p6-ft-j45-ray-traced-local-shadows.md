---
title: 'Ray-traced local shadows'
description: 'Point and spot lights that opt in'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j44-ray-traced-sun-shadows
    references: null
---

Ray-traced shadows for the point and spot lights that opt in.

<!--more-->

## What it is

`castsShadows` opts a point or spot light in; a bounded number per pixel, nearest first.

**Needs:** J44

**Touches:** The ray-traced half of [J27](../rendering/p4-ft-j27-rendering-not-yet-placed.md)'s spot
and point shadows

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.
