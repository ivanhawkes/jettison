---
title: 'Fire of any colour'
description: 'A torch, a jet, a burner and a green fire'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j145-richer-particles
---

A torch, a jet, a wok's burner and a copper-green fire, each a few lines over the same sheets (asked for by the user, 2026-12-28).

<!--more-->

## What remains

[Particles with pictures](../../03-done/rendering/p4-ft-j145a-particles-with-pictures.md) gave a flame's material its colours by heat, for a
particle's beginning and its end. It has no sheet for a narrow flame yet: a trial of 72 cells looked right with one source of radius 0.10 at the cube's foot, thrown up at 3 with a `velocity_random` of 0.3,
`burning_rate` 0.55, `vorticity` 0.15 and `flame_vorticity` 0.5, which `flame_sheet` in `scripts/make-particle-sheets.py` bakes as it does the camp fire. At 128 cells that takes some fifteen minutes of six cores, and
another four to cook.

- **Shipped as test content:** an oxy-acetylene torch, a small white-blue cone in a long pale blue one; a jet; a wok's burner, blue at its foot with
  orange licks that come and go; and a copper-green fire.
- **The light it throws agrees:** a lamp that names a flame's material takes that flame's mean colour, for a green fire with an orange
  glow on the walls is the first mistake anyone will make.
- **A page for artists** with the ramps of all of these.

**Done when** the four are filmed by night beside a wall that catches their light, the lamp's colour is the flame's with nothing said twice, and their cost is
measured to be the camp fire's, however many ramps there are.
