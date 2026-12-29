---
title: 'Probes kept up by rays'
description: 'Bounced light that follows lamps and doors'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p4-ft-j135a-rooms-lit-by-probes
    references:
        - p4-ep-j135-bounced-light
---

The probes' light worked out again a little each frame, so it follows the lamps, the doors and the sun.

<!--more-->

## What is built

The light by probes is laid at half size in a pass of its own before the opaque pass (`probe-light`), at 0.14 ms on the 5060 Ti and none on balance, but for 0.48 ms at the window: 0.3 was asked for, and it was 0.4 to 1.1
([figures](../../../rendering.md#rooms-lit-by-probes)).

## What remains

- **A budget of rays a frame**, spent on the probes near the view first, their light averaged over frames and faster
  where it changed much.
- **It goes on from the filling** ([rooms lit by probes](../../../rendering.md#rooms-lit-by-probes)), whose steps count what glows and bounce the light once more each: 575 probes of 128 rays take 0.21 ms on the 5060 Ti.
- **What a ray's hit reads** is 0.37 ms of the two rooms' window at 1440p on that card, where the rest of the reading costs less than nothing.
- **A probe a hair's breadth from a surface** leaves a faint edge in the light there; the 2021 paper moves such a one.
- **What a ray that meets nothing reads** is the sky, also in a sharp mirror's miss.
- **Moving things** are seen by the rays; a probe a door or a crate swallows is left out.
- **Two levels**, by the rays a frame, with a target set before building; a best guess is 1 ms at 1440p on the 5060 Ti
  for the everyday one. In a wood a ray whose hit is lit takes some 2.4 ns on that card, so a million are 2.4 ms
  ([measured](../../../forest-light.md#what-was-tried)); probes stay indoors, and a wood has [its own way](../../03-done/rendering/p4-ft-j177-a-woods-own-light.md).

**Done when** a lamp switched off darkens the room within half a second with no flicker; a door opened lets light in;
the walls are still in a still scene; and both levels are measured.
