---
title: 'Particles pushed and stopped'
description: 'Wind, turbulence and things to land on'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p4-ft-j145a-particles-with-pictures
    references:
        - p4-ep-j145-richer-particles
---

Particles that a draught carries and a floor stops.

<!--more-->

## What remains

- **Fields:** a wind, a pull towards a point (a constant pull on one emitter's own particles is [done](#done)), a whirl and a turbulence, each an entity with a reach, worked out on the
  GPU. The wind is the one [J136b](p6-ft-j136b-plants-by-the-thousand.md)'s leaves bend to.
- **Landing by a ray each**, for the few that matter, where a view misses what the [screen's depth](#done) does not know: to be judged.
- **What a landing does** besides bounce and die: slide or stick, with a birth in another emitter, so a spark leaves a wisp.
- **For the picture only.** Nothing in the simulation reads a particle, as now.

A particle's own landing sends no cue: the particles are on the GPU.

**Done when** sparks bounce on the corridor's deck and die there, dust in the lounge drifts by the vent, and ten
thousand of each are measured.

## Done

In J166 (2026-12-27), for a dying tube's sparks ([particles](../../../rendering-effects.md#particles)):

- **A constant pull** on an emitter's particles, `pull`, along the axes of the frame they are at rest in, in closed form with the drag.
- **A burst answers a [cue](../../03-done/audio-and-animation/p2-ft-j157-tags-and-cues-anything-answers.md)** by a line in the scene, `burstOn`, born at the cue's own moment. So a
  footstep can raise dust by the way it makes a sound.

In [J167](../../03-done/rendering/p2-ft-j167-sparks-that-bounce.md) (2026-12-27), for the same sparks:

- **[Landing](../../../rendering-effects.md#particles-that-land)** on what the camera sees, by the frame's own depth and normals: `landing: bounce` or `die`.
