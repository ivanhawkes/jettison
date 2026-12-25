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

Of the [alpha-tested materials](../../../rendering.md#alpha-tested-materials) it deletes:

- the program `depth_prepass_masked`, without MOTION, and the coverage it writes as its alpha (`depth_prepass.frag`);
- `RenderState::alphaToCoverage`, in `MaterialCache` and `PipelineCache`, `Geometry::AlphaToCoverage`, and its checks in `BrdfTests`;
- the sharpening of the alpha over a pixel (`MaskedCoverageOf`'s width): half of that coverage is the alpha at its cutoff, which is
  all that the prepass at one sample, the cascades, the rays and `mesh.frag`'s glass with holes ask.

## Decided

The user tried it on their own monitor and found it good in all situations (2026-12-26), so the lettering that
softens as the view turns is accepted, and the default may change once the cost is measured.
[J59d](../../03-done/characters/p6-ft-j59d-the-alpha-dither-with-j49.md) found that cut-outs lose nothing by it.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
