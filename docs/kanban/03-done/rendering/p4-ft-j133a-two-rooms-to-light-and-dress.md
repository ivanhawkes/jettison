---
title: 'Two rooms to light and dress'
description: 'A corridor and a lounge the new work shows in'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies: null
    references:
        - p4-ep-j133-decorated-station-interiors
---

Two rooms in the test content, a corridor and a lounge, plainly lit, for the cards after this one to dress.

<!--more-->

They are where the rest of [J133](../../00-epics/rendering/p4-ep-j133-decorated-station-interiors.md) and the [rooms lit by probes](../../01-to-do/rendering/p4-ft-j135a-rooms-lit-by-probes.md)
are judged. What they are, how they are lit and what each view costs is in [two rooms](../../../rendering.md#two-rooms).

## What was built

- **The scene**, `scene/two-rooms.yaml`, apart from `scene/interior.yaml`, whose figures stand: a corridor of six bays within the station kit's hull, a door, and a lounge with a
  window on space, a sofa, armchairs, a low table, a dining table and its chairs, a sideboard, and a planter with nothing in it.
- **Every lamp, seat and table a [group](../../../scene.md#groups)**, eleven in all.
- **Its models and textures** by `scripts/make-room-models.py`, in Blender, of our own design. Run twice it writes the same bytes.
- **Lamps with the lumens of real fittings**, by [shape](../../../rendering.md#light-shapes), and none to fill what is dark. The pictures are stark: ceilings and the walls turned from the lamps are near black.
- **Two rings and a door**: the corridor's worked out from its metal, 1.05 s, and the lounge's written, 0.7 s, for what stands in it is not counted. The `cue clap` is there to hear them by.
- **A walk through both**, the console's `sequence two-rooms`, 21 s, whose moments are the reference views.

What was settled, and why, is in the [decisions](../../../decisions.md#rendering).

## What it found

- A coarser level of detail took a flat's corner to its bevel's and shaded the whole of a wall panel by the bevel's normal. The models no longer share those corners. That the levels should weigh
  normals is [the simplifier's](../../../rendering.md#the-cooked-model) to mend.
- While a model's finer pages are still loading, its coarser surface lies under the one that rays trace, and shows it: at 4K, 180 frames in, the sofa had dark blotches with
  `--best` and a spot of sun on its seat without, the one gone by 300 and the other by 600. The lounge's reference view, a few frames in, has the spot. Not mended.

## Exit criterion, met

- **Both rooms are drawn at reference views with today's lights**: `two-rooms-corridor`, `two-rooms-door`, `two-rooms-lounge` and `two-rooms-window`.
- **Their cost is measured**, at 1440p on both cards, everyday and at its best: 7.9 to 11.9 ms and 20.0 to 23.4 ms on an RTX 5060 Ti. Roughly: the machine was not quiet.
- **The door is crossed with no step**, in the `audio` suite: over 5 m by millimetres, no room's share, ring or way moves by more than 0.002, and nothing clicks in the mix. With the lounge's
  edge made a centimetre deep it fails. It has not been judged by ear.

**Feature doc:** [two rooms](../../../rendering.md#two-rooms).
