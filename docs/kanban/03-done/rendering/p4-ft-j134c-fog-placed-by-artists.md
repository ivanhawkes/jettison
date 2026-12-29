---
title: 'Fog placed by artists'
description: 'Boxes and balls of fog, with drifting noise'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-30'
    due: null
    dependencies:
        - p4-ft-j134b-light-shafts-in-fog
    references:
        - p4-ep-j134-fog-and-light-shafts
---

Fog where an artist puts it: a leak in a corridor, mist along a floor, dust in a bay.

<!--more-->

## What was built

[Fog placed by hand](../../../rendering.md#fog-placed-by-hand) has how to place it, how it works, what it costs and its limits; [decisions](../../../decisions.md#rendering) has why.

- `FogComponent`, checked as a scene is read, and `FogLevelComponent`, by which a game opens a vent or empties a bay.
- `fog.glsl`, read by `hazed.glsl` for all that is seen through a haze, and by the shafts' grid.
- A lamp's `haze` up to 16, and the sun's, for beams in air as thin as a room's.
- The scene `fog`, and the reference views `fog`, `fog-plain` (light shafts off) and `fog-within`.

**Not into the grid, as was proposed**: a volume's thickness is a closed form and the grid has only its light. So where the grid is off a volume is still drawn.

**No cells.** Across a volume's edge on a wall, on a board and through a pane that refracts, the picture is the closed form's within two steps of the 8 bits shown, with light shafts on and off. None of a bank behind a wall two centimetres
thick is seen through it.

**With none in a scene** sixteen reference views, the haze's and the light shafts' among them, are as before to the byte.

**The leak is a jet**, by four balls end to end, after the user saw the first film, where two read as a loose puff.

**What it costs.** Eight volumes over the everyday shafts are 0.19 ms at 1440p on the 5060 Ti, of a mark of 0.3, and 0.33 where the floor is a mirror; sixteen are 0.55 and 0.79. The processor was busy with other work as they
were taken and the cards were not; two sets half an hour apart agree to 0.005 ms. With no fog in the mirror eight there are 0.20, and leaving out its billows or its light in the mirror saves nothing. So a mirror shows
all of it, for 0.03 over the mark in a room floored with one.

**Done when** the corridor has a low mist and a leak that starts and stops, a volume's edge shows no cells, and
sixteen in view are measured.
