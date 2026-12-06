---
title: 'Transmission through thin skin'
description: 'Backlit ears and edges glow, as in Unreal'
date: '2026-12-06'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j58a-pre-integrated-skin
    references:
        - p6-ft-j80-screen-space-subsurface-if-skin-asks
---

Light through thin skin, so a backlit face's ears and edges glow red as Betty's do in Unreal, where
pre-integrated skin leaves them black
([J105](../../../characters.md#j105-transmission-through-thin-skin)).

<!--more-->

## What remains

A transmission term in `mesh`'s skin variant: the light reaching a pixel from behind, through the
flesh's thickness along the light, read from the cascade's depth as Unreal's Subsurface Profile reads
its shadow map, attenuated by the skin's scattering radii and tinted by its transmission colour.
Exit criterion: Betty under the backlight beside Unreal's `face-lit-rear.png`, her ear rims, the
edges of her shoulders and her face's faint fill lit as Unreal lights them, the key-light frame
unchanged, and the term's cost on the 5060 Ti recorded.

## What exists

- Skin's scattering radii from the Subsurface Profile (`betty.unreal.yaml`, J58a's `skin`
  parameter), and its `transmissionTintColor`, recorded and not yet read.
- `mesh`'s `diffuseTransmission` parameter (`KHR_materials_diffuse_transmission`), held for a lobe
  that reads it ([the principled parameters](../../../rendering.md#the-principled-parameters)).
- The cascades' depth, which the opaque pass already samples for shadows.
- The comparison's scene: Unreal's lights and camera in engine terms, on
  [J80](p6-ft-j80-screen-space-subsurface-if-skin-asks.md).

## Why

Betty's backlit shot in Unreal (2026-12-06) glows red at her hair's edges and her ears' rims, rims
her shoulders white with an orange glow wrapping onto their fronts, and lights her face faintly red,
with no global illumination or sky light on. The engine draws her almost black. A screen-space pass
(J80) blurs light already on the skin and cannot make it; light through the flesh can. Pre-integrated
skin's weakness on thin parts was accepted until art asked
([expected issues](../../../characters.md#expected-issues)); her shots ask.
