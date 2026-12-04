---
title: 'The eye material and its overlays'
description: 'J58''s second and last step'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references:
        - p6-ep-j58-skin-and-eyes
---

The eye material and its overlays, J58b, J58's second and last step, taking J24's `BLEND` row.

<!--more-->

**The eye:** `mesh`'s eighth variant, `eye` (bit 128, `kVariantEye`), and its parameters `iris` (the
iris's radius in texture coordinates and in metres, and the cornea's height above it at its centre)
and `limbus` (the ring's half-width and strength), so `kMaxMaterialParameters` is 32, from 16, no
layout moved; `eye.glsl`'s `CorneaHeight` (a dome over the iris), `IrisParallax` (the view refracted
at the cornea's IOR, `mesh`'s `ior`, and followed down that height to a plane parallel to the
surface, the way along it) and `LimbalDarkening`; `mesh.frag` reads the base colour map at the
coordinates the way moves, by the tangent frame and the iris's radius in each unit, about the map's
centre as MetaHuman paints it, darkens the ring, and keeps the material's skin to the sclera.
**`BLEND`:** the cook gives a glTF material whose `alphaMode` is `BLEND` `alphaBlend`
(`kCookVersion` 15); `mesh`'s ninth variant, `alphaBlend` (`kVariantAlphaBlend`), makes the material
transparent and writes its light times its base colour's alpha and one less the alpha as the
transmissive blend's second output; one that reflects nothing, a black dielectric with no specular,
gathers no light.

**Decided:** a variant of `mesh`, not a program; the iris by parallax over a plane parallel to the
surface, not a plane across the eye's axis; `BLEND` as glTF's coverage, MetaHuman's overlays' looks
as library materials. **Measured** on the 5060 Ti (`render_test --offscreen --gpu 5060 --benchmark
300 --window 1920x1080`, three runs each, P0, the eye filling the frame's width from 25 mm, the sun
alone): the opaque pass 1.012 ms without the variant and 1.026 ms with it, 0.014 ms; the two
overlays 0.177 ms (0.849 ms without them), 0.626 ms before the shell gathered no light.

**The bench:** the generated eye, `models/characters/eye.glb` (an eyeball of 12 mm with a cornea
standing 1.8 mm over it, lids out into a patch of face, an occlusion shell over the eyeball's front
and a tear line along the lower lid, the last two `BLEND`), its maps painted by
`scripts/make-sample-textures.py` (`textures/characters/eye`), the materials
`materials/characters/eye`, `eye-lid`, `eye-occlusion` and `eye-tear-line`, and `scene/eye.yaml`.
Exit criterion as met: `BrdfTests` checks `IrisParallax` at two views against
`scripts/brdf-reference.py` (extended), within 1e-4 and in the surface's plane, none square on or
with no height, `CorneaHeight` and `LimbalDarkening`, and that `mesh`'s eighth and ninth variants
are `eye` and `alphaBlend`, the last alone transparent; the cook suite reads `BLEND` as `alphaBlend`
and `MASK` as nothing; two new reference views, `eye` and `eye-angle`, checked by eye (the iris
refracted, the pupil moved towards the viewer at the angle against the same view with no height, the
ring, the occlusion darkest at the corners and under the upper lid, the tear line along the lower
one), validation clean; the other 38 are unchanged to the pixel; the render, cook, geometry, app and
content suites pass ([eyes](../../../rendering.md#eyes),
[transparency](../../../rendering-effects.md#transparency),
[J58](../../../characters.md#j58-skin-and-eyes))
