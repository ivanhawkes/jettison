---
title: 'Atmosphere and planets'
description: 'Phase 10a'
date: '2026-11-13'
author: Ivan Hawkes
params:
    completionDate: '2026-11-13'
    due: null
    dependencies: null
    references:
        - p2-ep-ph10-presentation-polish
---

Phase 10a, atmosphere and planets.

<!--more-->

## Work

Done 2026-11-13. Catalogue entry 28. A frame written to a PNG from inside the frame loop
(`render/Screenshot.h`): `--screenshot` after `--after-frames` quiet frames, `--frame-step` for
clocks moved a fixed step and held while anything loads, `--run` for console lines before the first
frame, the console's `screenshot` and `orbit` commands, and `scripts/capture.sh`, whose reference
views (`source/test/frames/views.txt`) are a stage of the gate. Air and rings on a celestial body
(`AtmosphereComponent`, `RingsComponent`), as maths over a sphere in `atmosphere.glsl` and
`rings.glsl`, which the render suite runs as C++ against brute force
([atmospheres](../../../rendering.md#atmospheres-and-rings)): single Rayleigh and Mie scattering
with the Chapman function in closed form; rings of three bands and two gaps over noise, filtered to
the pixel. The frame's body list; the planet program's reddened terminator, haze, rings' shadow and
rings in front of the surface; an atmosphere program after the sky for the limb and the rings over
space. Clouds and city lights on the planet program from noise, the clouds drifting by a time-driven
parameter, the lights with a glow standing in for bloom. The celestial bodies in the environment's
capture, lit spheres with their air and rings, baked again as they move by a texel of it. Ostra has
Earth's air, clouds and cities; Corva, in a new Vesper scene, a gas giant's air and rings.

## Exit criterion

Met: the five reference views, the orbit scene as it opens, Ostra by day and by night, Corva and its
rings, and the Vesper scene as it opens, captured twice on lavapipe with no pixel differing, and the
gate holds every later change to them.
