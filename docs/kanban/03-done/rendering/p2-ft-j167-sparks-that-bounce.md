---
title: 'Sparks that bounce'
description: 'They skip, scatter and die on what they hit'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references:
        - p4-ft-j145c-particles-pushed-and-stopped
        - p4-ep-j145-richer-particles
---

Sparks that hit a floor or a wall, skip off it, scatter and go out (asked for by the user, 2026-12-27, for the dying
lamp of J166's dark hall).

<!--more-->

The first part of [particles pushed and stopped](../../01-to-do/rendering/p4-ft-j145c-particles-pushed-and-stopped.md), taken before its winds and
fields. It needs the downward pull and the bursts on a cue that J166 adds.

Built on 2026-12-27.

## What was built

- **[`landing`](../../../rendering-effects.md#particles-that-land)**, an emitter's setting: `pass`, as before and by default, `die` or `bounce`. An emitter of the last
  two is stepped by a program of its own (`particles_land`, `particle_landing.glsl`), in a pass, `particles-landing`, that takes the place of `particles` in the frames that have
  one.
- **This frame's depth and normals, not the last one's.** The prepass was already before the step, so there is no older camera, origin or jitter to take a surface back
  from, and nothing for a recording's lead to cover but the sparks themselves.
- **The hall's sparks bounce.** Its shower and its strays live 2.2 s in place of 1, or most would be out before the deck, are a little larger at their end, and the shower has 1,024 slots, or a strike's
  births put out sparks still alive. All are thrown from 7 cm lower: from inside the tube's cap they landed on the cap. Its lights, sounds and times are as they were.
- **A bench and reference view, `sparks`** (`scene/sparks.yaml`): ten thousand on a deck, a ramp and a block, and a pillar they pass behind.

## What was decided

In [decisions](../../../decisions.md#transparency-particles-and-post-processing), with the numbers, best guesses open to change: a surface is met by crossing its plane, in place of the card's
depth no further in front than a spark moves in a frame. On a deck seen aslant, how far a spark is behind the picture is many times how far it is under the deck, so that
rule would miss landings; the plane's is as strict with a pillar. No ray was needed, and none is built.

Nothing in the simulation changed: no save, snapshot or hash, no cue and no sound. No Linux-only code was added, and Manifest is not touched.

## Exit criterion, as met

| Asked | Held to |
| --- | --- |
| They skip, scatter and die on the deck | In a recording of the hall, its camera moving throughout. In the render suite: over 100 of 120 sparks land twice or more, each hop lower; the ones that lie do not move at all; all are out by their lifetime |
| None bounces off what it passes behind | Behind a pillar, and a hand's breadth past a table's edge, the sparks' paths are to the bit those of sparks that pass, by a camera that moves |
| Two recordings the same | To the byte, by `scripts/record-video.py hall.mp4 --to 22 --size 1920x1080 --best --samples 8 --gpu 5070 -- build/clang-release/source/test/render_test --scene build/clang-release/source/test/content/scene/hall.yaml --run "volume music 0" --run "sequence hall"`. Begun later, a recording has the sparks where they were, but for the odd one; at 60 and at 480 frames a second they are within 5 mm |
| One that does not bounce costs what it did | It has the same plan, pass and program; the views `particles`, `effects` and `orbit` are the same to the pixel |
| Ten thousand timed | On 2026-12-28, on a quiet machine: 0.003 ms of an RTX 5060 Ti in `particles-landing`, and the frame at 1080p 1.155 ms against 1.153 for the same sparks passing through ([particles that land](../../../rendering-effects.md#particles-that-land)) |

## What it does not do

What a screen does not know: a spark off it, or behind a crate, falls on through the deck. One surface a frame. Surfaces that move through the sparks' frame are met where they are, and give
a spark none of their speed.
