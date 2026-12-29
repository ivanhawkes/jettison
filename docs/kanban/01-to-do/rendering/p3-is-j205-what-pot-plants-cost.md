---
title: 'What pot plants cost'
description: 'A planter of leaves close up costs too much'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ft-j133e-pot-plants
        - p4-ft-j133a-two-rooms-to-light-and-dress
        - p4-ft-j135b-probes-kept-up-by-rays
---

A planter of leaves close up costs too much for what it is.

<!--more-->

## What is wrong

The lounge's [five plants](../../../rendering.md#pot-plants) over the whole view add some 4.6 ms at 2560 x 1440 on the RTX 5060 Ti, everyday, a third on top of the frame, and 2.5 ms on the 5070 Ti; across the
room 1.8 and 1.0. The figures are rough, taken with other work on the machine, and are to be taken again first on a quiet one.

- **Nearly half is small triangles** in the opaque pass, 2.1 ms, and as much with no lamp's ray traced from them.
- **As much again is ambient occlusion by rays,** 2.0 ms, only close up: `--no-ray-occlusion` saves it.
- **The three ferns are about two thirds** of it all.
- **Rooms with no leaf in sight pay as well** (J135b). [Reading the probes](../../../rendering.md#probes-follow) costs 0.26 ms in the corridor, 0.32 at the door and 0.43 in the lounge, against a mark of 0.3. All of the
  corridor's is there only since a ray's hit may be on a leaf, a branch J133e put into `HitRadiance`: without it, reading costs nothing there.

## What to try

The user wants what is costly at two levels, one for every day and one for good hardware and films. The cheapest that does it, by measure:

- **Fewer triangles by distance sooner:** a level for leaves that keeps their outline and drops the arch, the fold and the wave, which are what most of the triangles are for.
- **Leaves left out of the occlusion's rays,** or in them at a coarse level, with the screen's depth for what is between them.
- **The leaf's part of what a ray hits** out of the way of a view that has no leaf to show.
- **A cheaper plant for every day,** the full one with `--best` and in films: the ferns first.

**Done when** the planter over the whole view adds no more than 2 ms at 2560 x 1440 on the 5060 Ti at the everyday level, the full one is still there to be asked for, a room with no leaf in sight pays nothing for them, `two-rooms-plants` looks as it did at that, and no
plant changes to be seen as the camera comes up to it.
