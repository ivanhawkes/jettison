---
title: 'Mega Geometry'
description: 'NVIDIA''s cluster acceleration structures'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j42-ray-tracing-foundation
        - p2-ft-j43e-the-geometry-budgets-default-measured
    references: null
---

RTX Mega Geometry where the device has it.

<!--more-->

## What it is

`VK_NV_cluster_acceleration_structure` where present: a traversal pass writing the raster's and the
rays' cuts, CLAS per loaded meshlet and per-instance structures from the rays' cut, which streams
like the raster's; checked on Lythir by `scripts/mega-geometry-check.sh`, outside the gate.

**Needs:** J42, J43

**Touches:** —

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#stages),
each stage's exit criterion.
