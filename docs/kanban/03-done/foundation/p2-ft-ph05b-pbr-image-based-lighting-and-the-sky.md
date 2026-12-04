---
title: 'PBR, image-based lighting and the sky'
description: 'Phase 5b'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph05-space-rendering
---

Phase 5b, PBR, image-based lighting and the sky.

<!--more-->

## Work

Done 2026-11-11. glTF's metallic-roughness BRDF (`shaders/include/brdf.glsl`) under one lighting
include (`lighting.glsl`) that adds the sun, the stand-in light list and the environment; a
procedural sky per system (`SkyComponent`: a seeded starfield, the galaxy's band, a nebula) drawn
behind the scene by `sky.glsl`, and baked by `Environment` into a cube map, GGX-prefiltered specular
levels and an irradiance cube by filtered importance sampling, with the split sum's lookup table
made once; the `unlit` program; Khronos PBR Neutral tonemapping in the output pass. The light's
ambient colour is retired: a scene that sets one is refused, and the sky lights what the sun does
not.

## Exit criterion

Met: `orbit.yaml`'s station is lit by Halcyon and by its sky, against the starfield, and the sample
scene by its key light and a brighter sky. The render suite compiles `brdf.glsl` and `tonemap.glsl`
as C++ and checks them against the glTF specification's formulas and a quadrature of the split sum
(`scripts/brdf-reference.py`). The smoke test bakes each scene's environment at load and again on
its reload, under validation and synchronization validation.
