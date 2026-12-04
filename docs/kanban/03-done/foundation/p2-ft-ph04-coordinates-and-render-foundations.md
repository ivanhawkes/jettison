---
title: 'Coordinates and render foundations'
description: 'Phase 4'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph00-the-first-plan-phases-0-to-13
---

Phase 4, coordinates and render foundations.

<!--more-->

## Work

Done 2026-11-11. Double-precision positions, camera-relative rendering, reversed-Z infinite
projection, the celestial clock and on-rails orbits, VMA, linear/HDR colour pipeline, a pass list
with compute passes beside graphics ones, the MSAA HDR target and its resolve, per-frame storage
buffers, debug draw, cameras (orbit, chase, cockpit, map). Filled in are `celestial` (frames, Kepler
orbits evaluated on rails, body rotation, star systems read from YAML and resolved, and presentation
time interpolated between steps) and, in `render`: VMA, with a leak reported at teardown; Vulkan
1.3, dynamic rendering and synchronization2; the declared pass list (`PassList.h`), its barriers
derived at start-up; a 4× multisampled RGBA16F target resolved for the output pass; the frame
constants, skin palette, light list and debug lines per frame in flight; pipelines by program and
render state, with shared GLSL includes; scene transforms in double precision, made camera-relative
before they become floats; reversed-Z with an infinite far plane; debug draw; the four camera rigs
and eased transitions; procedural spheres and boxes; and the sun in the frame constants. Debug
builds run synchronization validation. Two pieces moved: the renderer interface (`IRenderer.h`) to
phase 6, with the scene's move out of `render`, since the scene still owns device models ([parked
code](../../../history/architecture-notes.md#from-architecture)); and the first compute program on
the GPU to phase 5's cluster passes (compute nodes are planned and their barriers tested today).

## Exit criterion

Met: in `assets/scene/orbit.yaml` a station orbits an Earth-sized planet 150 million km from its
star, at real scale. Taken through the engine's path and compared with a double-precision reference
for ten seconds of frames at 1080p, the station is within 0.0002 px of where it should be and the
planet within 0.004 px, following either one; a pipeline that makes positions floats first is 1,200
px out on the same frames. The smoke test walks that scene and the sample scene with validation,
synchronization validation and VMA, and a leaked allocation fails it.
