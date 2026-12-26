---
title: 'Fog placed by artists'
description: 'Boxes and balls of fog, with drifting noise'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p4-ft-j134b-light-shafts-in-fog
    references:
        - p4-ep-j134-fog-and-light-shafts
---

Fog where an artist puts it: a leak in a corridor, mist along a floor, dust in a bay.

<!--more-->

## What remains

- **A fog volume** is an entity: a box or a ball with a density, a colour, a glow and soft edges, added into J134b's
  grid.
- **Noise** that drifts through it, so it is not flat.
- **From a game:** its density may be driven as a light's intensity is, for a vent that opens or a bay that empties.
- **Where the grid is off**, a volume is left out, or drawn by a ball's or a box's closed form if that is cheap. To
  settle.

**Done when** the corridor has a low mist and a leak that starts and stops, a volume's edge shows no cells, and
sixteen in view are measured.
