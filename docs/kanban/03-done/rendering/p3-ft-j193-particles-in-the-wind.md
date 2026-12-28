---
title: 'Particles in the wind'
description: 'Smoke and flames lean with the gusts'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references:
        - p4-ep-j145-richer-particles
---

Smoke and flames that lean with the gust the grass about them leans with (asked for by the user, 2026-12-28).

<!--more-->

Built on 2026-12-28.

## What was built

- **[The wind on particles](../../../rendering-effects.md#particles):** an emitter's `wind`, 0 to 1, is the share of the scene's wind that reaches its particles, by drag towards it and not towards rest. It is the
  plants' own field, at the same place and moment.
- **`windLean`:** a flame's bed holds it, so its picture's top goes over its foot by the wind there.
- The camp fire of `scene/fire.yaml` stands behind a wall and has 0.4 of the breeze.

## What was decided

- **The step stays closed:** drag towards a wind is drag towards rest and a pull of the drag times the wind beside it, so `StepParticle` did not change.
- **A gust is taken at each frame's moment.** A capture is the same to the byte every run. Paths at two frame rates differ by as much as a gust changes in a frame, which was reasoned and not measured.
- **Both are 0 unless given,** so nothing drawn before moves, and what is indoors stays still.
- The wind is the one breeze of 3.5 m/s that every scene has (`kBreeze`), until a scene has its own.
- What a particle is culled by reaches as far as the strongest gust can carry it.

## Exit criterion, as met

| Asked | Held to |
| --- | --- |
| A gust leans the smoke as it lays the grass | One field for both, by the same function; filmed in the wood, grass about the fire |
| A capture the same every run | The `fire` and `fire-fine-rays` views, three times to the byte |
| The views without wind do not change | All 130 others, to the pixel |
| 10,000 sparks under 0.01 ms more to step | 0.003 ms with it and without, on an RTX 5060 Ti |
| Filmed in still air and in a breeze | By night in the yard, 10 s each, and in the wood in the breeze |

The draught of a fan, a thruster or a vehicle that passes does not reach particles, and a puff is not stretched along the wind.
