---
title: 'Light shafts in fog'
description: 'Fog lit and shadowed by the sun and lamps'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p4-ft-j134a-haze-over-everything
    references:
        - p4-ep-j134-fog-and-light-shafts
        - p2-ft-j133b-exposure-and-light-units
---

Fog that the sun and the lamps light and that things shadow, so a beam is seen in it.

<!--more-->

## What remains

- **A grid over the view**, its cells growing with distance: a compute pass lights each cell, a second adds them up
  from the camera outwards, and J134a's function reads the sum. To read first: Wronski, "Volumetric Fog" (SIGGRAPH
  2014), and Hillaire's physically based version of it (SIGGRAPH 2015).
- **Its lights** are the clusters' and the sun, by the functions lit particles have (`ShadeVolume`), shadowed by rays
  where the device can and by the cascades for the sun where it cannot. A spot with no shadow shines through walls, so
  a lamp says how much it lights the fog.
- **Steadiness:** few samples a cell, moved each frame and averaged with the last frame's grid, so a moving light must
  leave no trail.
- **Cost:** a best guess of 1 ms at 1440p on the 5060 Ti for the everyday level, set before building, and a finer grid
  for the costly one.

**Done when** the sun through the lounge's window and a spot through a grille show shafts that a passing figure
breaks; a lamp swung through fog leaves no trail a viewer would notice; smoke and glass stand in it with no seam; both
levels are measured; and with it off the frame is J134a's to the byte.
