---
title: 'Temporal AA the default, MSAA gone'
description: 'One anti-aliasing path, once pictures agree'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j49a-motion-history-and-temporal-aa
        - p6-ft-j59d-the-alpha-dither-with-j49
    references:
        - p6-ep-j49-temporal-foundation-glossy-reflections
---

J49a's temporal anti-aliasing made the default, then the only one (the user's decision of 2026-11-25), once
its pictures are agreed to be the better.

<!--more-->

## What remains

What J49a found worse with it, small lettering that softens while the view turns, put right or accepted; the cost of both measured on both cards
([J49a](../../03-done/geometry-and-ray-tracing/p6-ft-j49a-motion-history-and-temporal-aa.md)); the default changed and the reference views drawn again; then MSAA, its
resolves, its shader variants and the setting taken out, which is what lets the visibility buffer
([J50](p6-ft-j50-visibility-buffer-and-software-raster.md)) in.

## Waiting on the user

Whether the temporal pictures are the better ones, at 1080p and 1440p on a desk monitor.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
