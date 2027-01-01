---
title: 'Light shafts in fog'
description: 'Fog lit and shadowed by the sun and lamps'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2027-01-01'
    due: null
    dependencies:
        - p4-ft-j134a-haze-over-everything
    references:
        - p4-ep-j134-fog-and-light-shafts
        - p2-ft-j133b-exposure-and-light-units
---

Fog that the sun and the lamps light and that things shadow, so a beam is seen in it.

<!--more-->

## What was built

[Light shafts](../../../rendering.md#light-shafts) has how they work, what they cost and their limits; [decisions](../../../decisions.md#rendering) has why.

- The haze's `albedo` and `boxed`, and a lamp's `haze`, how much it lights the haze.
- The grid: `shafts_light.comp`, `shafts_steady.comp` and `shafts_sum.comp`, `ShaftGrid.cpp` and `RendererShafts.cpp`, read by `hazed.glsl` for all that is seen through a haze.
- The setting, `--light-shafts` and `render.lightShafts`: `off`, `on` and `high`.
- The scene `shafts`, and the reference views `shafts`, `shafts-high` and `shafts-maps`, the last with no rays.

**Against sums.** The render suite holds a wall, a board, a pane that refracts, a particle and the sky, seen through a haze the sun lights, to the closed form within two steps of the 8 bits
shown, and the haze about a lamp to a sum over 20,000 steps.

**No trail.** A lamp swung four metres in a fifth of a second, with a post before it, leaves the next frame within 8 steps of one where it has long stood there. One put out leaves nothing in the very next frame.
A room flown on by a hundred metres each frame keeps its picture within 4.

**With it off** a haze with an albedo is the one without to the bit, and fourteen reference views, `haze` and `tower` among them, came out as they were.

**Timed** (2027-01-01): both levels at 1440p on both GPUs, [the table](../../../rendering.md#light-shafts). The mark of 1 ms for the everyday level on the RTX 5060 Ti is met: 0.58 to 0.86 ms of the whole frame.
The lounge's haze was not kept from the first table, so its box is a new one.

**Done when** (met) the sun through the lounge's window and a spot through a grille show shafts that a passing figure
breaks; a lamp swung through fog leaves no trail a viewer would notice; smoke and glass stand in it with no seam; both
levels are measured; and with it off the frame is J134a's to the byte.
