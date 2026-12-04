---
title: 'RmlUi''s layers, filters and shaders'
description: 'And the UI stencil''s fallbacks on a GPU'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

What the UI's drawing still lacks: RmlUi's layers, filters and shaders, and the stencil's fallbacks
tried on a device.

<!--more-->

## What remains

- RmlUi's layers, filters and shaders (`filter`, `backdrop-filter`, `mask-image`, gradients drawn as
  shaders), which want render targets of their own, as the post chain's are.

Until then RmlUi's defaults draw nothing for them, and no screen uses them.

- The UI stencil's `D24_UNORM_S8_UINT` and `D32_SFLOAT_S8_UINT` fallbacks tried on a device without
  `S8_UINT`; lavapipe draws them forced (`--ui-stencil`), in the `clip-masks-d24` and
  `clip-masks-d32`
  reference views.

## What exists

RmlUi's geometry, textures, scissor and transforms drawn through `Render::Overlay`; its clip masks,
for overflow clipped by a rounded border or while transformed, through a stencil of the output
pass's own (`Render::OverlayMask`).

**Feature doc:** [UI, input and localisation](../../../ui.md).
