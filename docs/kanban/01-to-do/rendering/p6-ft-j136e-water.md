---
title: 'Water'
description: 'Waves, shores and what is seen below'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136a-terrain
    references:
        - p6-ep-j136-ground-plants-and-water
        - p4-ep-j134-fog-and-light-shafts
---

Lakes, rivers and seas: a surface with waves, a shore, and what is seen through it.

<!--more-->

## What exists

[Refraction](../../../rendering-effects.md#refraction) through a surface, with its colour by depth, and reflections by
rays.

## What remains

- **Waves**, from a pond's ripple to a sea's swell, each vertex's place last frame given with it for the motion.
- **The shore:** soft edges by depth, foam, and wet ground.
- **Below it** is [fog](../../00-epics/rendering/p4-ep-j134-fog-and-light-shafts.md) of another colour, with the
  light's pattern on the bed.
- **Floating** is the simulation's, which is the same on every machine: it needs waves worked out there, not read back
  from the GPU. [Scope](../../../scope.md#physics) has water and wind out as forces, and the game that floats a boat
  settles that.

**Done when** the first game's water is drawn within its budget, and seen from above, from below and across the line
between.
