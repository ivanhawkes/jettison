---
title: 'Light shapes, profiles and patterns'
description: 'Tubes, panels, beam profiles and gobos'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j133b-exposure-and-light-units
    references:
        - p4-ep-j133-decorated-station-interiors
        - p6-ft-j132-softer-shadows-by-a-lamp
---

Lights shaped as the fittings that make them: tubes, panels and balls, beam profiles, and patterns thrown through a
spot.

<!--more-->

## What exists

Point and spot lights. A lamp's `size` widens its shadow alone
([J132](../../03-done/geometry-and-ray-tracing/p6-ft-j132-softer-shadows-by-a-lamp.md)): its highlight is still a
point's, so a strip light shows as a dot in a polished floor.

## What remains

- **Shapes:** a ball, a tube and a rectangle, whose light and highlight are the shape's. To read first: Heitz et al.
  (2016), linearly transformed cosines, for the rectangle; Karis (2013), the representative point, for the ball and
  the tube.
- **Profiles:** how bright a real fitting is each way, from the maker's IES file, cooked to a small texture.
- **Patterns:** a texture thrown through a spot's cone, for blinds, grilles and gobos, from the [bindless
  table](../../../rendering.md#materials-and-programs).
- **One change of the format.** The scene's light and `GpuLight` take all three at once, and keep a finite range, on
  which the [clusters](../../../rendering.md#clustered-lights) stand.
- **Everywhere a light is read:** surfaces, hair and skin, particles, and what a ray hits, by the shared functions.
  The soft shadows take their breadth from the shape.

**Done when** a panel's and a tube's light match a reference summed over many points, in the render suite; the
corridor's strip lights are mirrored as strips with reflections by rays on and off; a scene with none of the three
costs what it did; and the cost of a pixel lit by each shape is measured.
