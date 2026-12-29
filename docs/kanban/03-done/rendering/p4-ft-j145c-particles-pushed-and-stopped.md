---
title: 'Particles pushed and stopped'
description: 'Wind, turbulence and things to land on'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies:
        - p4-ft-j145a-particles-with-pictures
    references:
        - p4-ep-j145-richer-particles
---

Particles that a draught carries and a floor stops.

<!--more-->

## Done

On 2026-12-29:

- **[Fields](../../../rendering-effects.md#fields):** `forceField` on an entity, a wind, a pull, a whirl or a turbulence with a reach. An emitter that none reaches is stepped by the program it was. They know nothing of
  particles, so that the leaves of [J136b](../../01-to-do/rendering/p6-ft-j136b-plants-by-the-thousand.md) and the grass can bend to the same wind; only particles read them yet.
- **`landing: slide` and `stick`,** and **[what a particle leaves](../../../rendering-effects.md#what-a-particle-leaves)** in another emitter where it lands or goes out, the same every run.
- **`scene/pushed.yaml`** and its reference view `pushed`: a grinder's sparks and their wisps, filings on a chute, embers in a whirl, dust by a vent.

In J166 (2026-12-27), for a dying tube's sparks ([particles](../../../rendering-effects.md#particles)):

- **A constant pull** on an emitter's particles, `pull`, along the axes of the frame they are at rest in, in closed form with the drag.
- **A burst answers a [cue](../audio-and-animation/p2-ft-j157-tags-and-cues-anything-answers.md)** by a line in the scene, `burstOn`, born at the cue's own moment. So a
  footstep can raise dust by the way it makes a sound.

In [J167](p2-ft-j167-sparks-that-bounce.md) (2026-12-27), for the same sparks:

- **[Landing](../../../rendering-effects.md#particles-that-land)** on what the camera sees, by the frame's own depth and normals: `landing: bounce` or `die`.

In [the two rooms](../../../rendering.md#two-rooms) (2026-12-29), with content alone:

- **Sparks on the corridor's deck,** from a short behind the louvres of its second bay, when `cue short service-short` says so and never by itself.
- **Dust by the lounge's vents,** under the window's bench, faint in the sun's light.

## Left out

- **A ray each, left** (judged 2026-12-29, for a view that does miss it). The ray is not what it costs: ten thousand would be some 0.001 to 0.005 ms of an RTX 5060 Ti, reckoned from the 0.4 ms
  that a lamp's shadow by rays adds to a frame of 2560 x 1440, and not tried. It would need the rays' structures in every frame that has such an emitter, and a second picture for what has
  no rays. What it would mend, counted with the suite's camera for sparks as the workshop's, among boxes much as its things are: from the front 2 to 4 in a hundred go through something, from 30 degrees round 24,
  and two thirds from where the grinder is in the way. What hides the deck there hides them as they go through it, by reasoning and not by a count. What does show is a heap that has fallen through its chute when the camera
  [comes back to it](../../../rendering-effects.md#particles-that-land).

## Exit criterion, met

Sparks bounce on the corridor's deck and die there (`two-rooms-sparks`), and dust in the lounge drifts by the vent (`two-rooms-window`). Ten thousand of each are [measured](../../../rendering-effects.md#what-fields-and-landings-cost).
