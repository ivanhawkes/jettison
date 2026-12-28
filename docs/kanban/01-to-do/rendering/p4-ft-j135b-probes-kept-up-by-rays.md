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

## What remains

- **A budget of rays a frame**, spent on the probes near the view first, their light averaged over frames and faster
  where it changed much.
- **Glowing surfaces count**, so a sign or a screen lights the wall beside it, which an artist now does with a lamp.
- **More than one bounce** for nothing more, as a hit reads the probes itself.
- **Moving things** are seen by the rays; a probe a door or a crate swallows is left out.
- **Two levels**, by the rays a frame, with a target set before building; a best guess is 1 ms at 1440p on the 5060 Ti
  for the everyday one. In a wood a ray whose hit is lit takes some 2.4 ns on that card, so a million are 2.4 ms
  ([measured](../../../forest-light.md#what-was-tried)); probes stay indoors, and a wood has [its own way](../../03-done/rendering/p4-ft-j177-a-woods-own-light.md).

**Done when** a lamp switched off darkens the room within half a second with no flicker; a door opened lets light in;
the walls are still in a still scene; and both levels are measured.
