---
title: 'Softer shadows by a lamp'
description: 'A lamp with a size, its shadow with an edge'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j49b-soft-sun-shadows-denoised
    references:
        - p6-ft-j45-ray-traced-local-shadows
        - p6-ft-j59c-alpha-tested-geometry-for-ray-queries
---

A lamp's shadow is one ray to a point, so its edge is as sharp a metre from what casts it as beside it.

<!--more-->

## What exists

One hard ray to each of the four nearest lights that cast ([local shadows by rays](../../../rendering.md#local-shadows-by-rays), J45). A
light has no size: `kLampRadius` only ends the ray short of the lamp's own glass. It shows most in a portrait by a lamp, where the
head's outline is cut into the wall behind and the nose's into the cheek.

[J59c](../../03-done/characters/p6-ft-j59c-alpha-tested-geometry-for-ray-queries.md) has that portrait, Betty by a lamp and her hair close
by one, and what they cost: 2.76 and 6.51 ms a frame on the 5070 Ti at 1920 × 1080 with everyday hair, 1.79 and 5.01 of it in the opaque
pass. Its pictures and scenes are in `build/captures-cutouts` of the lane that built it, not in the repository.

## What remains

- **A light's size** (`Scene::LightComponent`, a scene file's `light`), none by default, which is today's hard edge.
- **Its ray to a point of the lamp**, turned by the frame's number, in place of the one to its middle, and the noise taken out on
  J49a's history as [J49b](../../03-done/geometry-and-ray-tracing/p6-ft-j49b-soft-sun-shadows-denoised.md) does the sun's. Not several rays a light: up to four lights
  a fragment have one each, and through hair one is already dear.
- **To settle first:** up to four lights a fragment share the lit pass, where a denoiser wants each light's shadow apart from its light.
  One mask for the nearest alone, the rest hard, is the least that would do for a portrait.
- **What has no history** (blended strands, glass, particles, a frame under MSAA) keeps the hard ray, unless its noise is seen to pass.

## Exit criterion

The shadow on the wall behind Betty by a lamp widens at its edge with the lamp's size and is sharp where it touches; it is still in a
still scene and trails nothing past a few frames; a light with no size draws as it did to the byte; the cost of J59c's two
scenes by a lamp is recorded on both cards.

**Design:** [dense geometry and ray tracing](../../../dense-geometry-and-ray-tracing.md#j49-temporal-foundation-and-glossy-reflections).
