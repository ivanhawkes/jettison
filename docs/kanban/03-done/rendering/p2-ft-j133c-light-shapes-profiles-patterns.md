---
title: 'Light shapes, profiles and patterns'
description: 'Tubes, panels, beam profiles and gobos'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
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

A light may be a ball, a tube or a panel, spread its lumens by a maker's file, or throw a picture through a spot's cone. The fields, the way
each is lit, who reads it, what it costs and its limits are in [light shapes](../../../rendering.md#light-shapes).

## What was built

- **One change of the format**: `shape`, `length`, `width`, `profile` and `pattern` on `LightComponent`, beside the `size` it had, and one more
  vector in `GpuLight` (96 bytes). The range stays finite, so the clusters are as they were.
- **Shapes by linearly transformed cosines** (`light_shapes.glsl`), after Heitz et al. (2016), with the authors' table (`LightLobes.h`). Karis' representative point (2013)
  was read and not taken: one way for all three shapes is less code, and right at an edge and at a horizon.
- **Profiles**: `jettison_cook` makes an `.ies` file a texture of 128 x 128 (`Cook::ReadProfile`), and refuses a bad one by its line.
- **Patterns**: a texture's red through a spot's cone, read at the level its distance asks for.
- **Every reader of a lamp** through `light_list.glsl`: surfaces, skin, hair, coats, particles, fire and smoke, and what a ray hits. Soft shadows draw
  their rays to places over the shape.
- **The code for it compiled in only once a scene has such a light** (`PipelineCache::FitLights`).
- **Test content**: `scene/light-shapes.yaml`, with its reference view, and a small `.ies` file and a blind of our own.

What was settled, and why, is in the [decisions](../../../decisions.md#rendering).

## Exit criterion, met

- **A panel's, a tube's and a ball's light match a reference summed over many points**, in the `render` suite: 180,000 points a shape, within 7% for views to 45° or so and
  40% along a floor, where the fit is at its worst. The lumens each sends out all round are its own, to 1%, and a panel gives a card the lux it should, to 2%.
- **A corridor's strip lights are mirrored as strips** with reflections by rays on and off, where as points they were dots: looked at, in the station's
  corridor with eight tubes. The `light-shapes` view holds a tube over a polished floor, by rays.
- **A scene with none costs what it did**: a wall lit by eight plain lamps takes 0.551 ms in the opaque pass, and took 0.549, at 1440p on an RTX 5060 Ti. Twenty-two views
  with lamps, fires, skin and hair in them are the same to the byte, and no reference moved.
- **The cost of a pixel lit by each** is [measured](../../../rendering.md#light-shapes), roughly: the machine was not quiet.

**Feature doc:** [light shapes](../../../rendering.md#light-shapes).
