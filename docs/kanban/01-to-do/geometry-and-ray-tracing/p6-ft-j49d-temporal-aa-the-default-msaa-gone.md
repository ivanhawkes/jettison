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

The cost of both measured on both cards
([J49a](../../03-done/geometry-and-ray-tracing/p6-ft-j49a-motion-history-and-temporal-aa.md)); the default changed and the reference views drawn again; then MSAA, its
resolves, its shader variants and the setting taken out, which is what lets the visibility buffer
([J50](p6-ft-j50-visibility-buffer-and-software-raster.md)) in.

## Decided

The user tried it on their own monitor and found it good in all situations (2026-12-26), so the lettering that
softens as the view turns is accepted, and the default may change once J59d is done and the cost is measured.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
