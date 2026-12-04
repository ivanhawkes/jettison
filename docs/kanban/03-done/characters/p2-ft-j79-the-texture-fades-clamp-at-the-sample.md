---
title: 'The texture fade''s clamp at the sample'
description: 'The clamp as the sample''s least level'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j79-texture-streaming
---

The texture fade's clamp held where the level is taken,
[J79](../../00-epics/characters/p6-ep-j79-texture-streaming.md)'s last review finding (the
2026-12-03 batch's cross-review, F7).

<!--more-->

`MaterialTextureGrad` had stretched its derivatives by the levels between its own estimate of the
sampler's level and the clamp, an estimate at the footprint's exact axis ratio, and a device whose
level differs from it as Vulkan allows (a rounded anisotropic rate, an approximate length or
logarithm) could sample finer than the clamp: lavapipe, its sampler at 16x, took level 1.21 for a
clamp of 1.25. `material.glsl`'s `MaterialTexture` and `MaterialTextureGrad` now give the clamp to
the sample as its least level of detail (`textureClampARB`, `textureGradClampARB`,
`GL_ARB_sparse_texture_clamp`: SPIR-V's `MinLod` operand), which the device now has to offer
(`shaderResourceMinLod`), and what served the estimate is gone: `texture_lod.glsl`'s `FootprintLod`,
specialisation constant 1 (`PipelineCache`'s `kAnisotropyConstant`, `DeclaresFloatConstant`) and the
program descriptor's `materialAnisotropy`.

**Decided:** a required feature, as dual-source blending is, not an optional path with a fallback:
the RTX 5060 Ti, the 5070 Ti and lavapipe all have it (vulkaninfo, 2026-12-03), and a fallback would
be a second build of every material program and a reference view drawn with it off ([GPU
code](../../../coding-standards.md#gpu-code)) for devices the engine has not met;
`VK_EXT_image_view_min_lod` not taken, as its clamp is the image view's, every draw's at once, not
the slot's. Exit criterion as met: the render suite samples a texture whose five levels are each a
colour of their own through `MaterialTextureGrad` on lavapipe, the material sampler at 16x
(`MaterialSampleTests.cpp`, `material_sample.comp`): a texel a pixel reads level 0 with no clamp,
three quarters of level 1 and a quarter of level 2 at a clamp of 1.25, and levels 2 and 3 halved at
2.5; a footprint of 8 texels by 3 clamped at 2, the review's counterexample, reads level 2 alone;
one coarser than its clamp keeps its own level, and one of no footprint takes the clamp's; with the
clamp left out it reads levels 0 and 1, and with the stretched derivatives 0.04 of level 1 too many
at 1.25; the render, app and resource suites and the smoke test, validation enabled, pass ([the
texture fade](../../../rendering.md#the-texture-fade))
