---
title: 'Fire of any colour'
description: 'A torch, a jet, a burner and a green fire'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references:
        - p4-ep-j145-richer-particles
---

A torch, a jet, a wok's burner and a copper-green fire, each a few lines over the same sheets (asked for by the user, 2026-12-28).

<!--more-->

Built on 2026-12-28.

## What was built

- **A narrow flame's sheet**, `textures/effects/narrow-flame-mask.png`, baked by `scripts/make-particle-sheets.py` at 128 cells, its foot drawn in to a nozzle.
- **Four fires**, `scene/fires.yaml`: an oxy-acetylene torch, a jet, a wok's burner and a copper-green fire, their materials in `materials/effects`.
- **A lamp takes a flame's colour:** `flame: <material>` in place of `color`, worked out once as the scene is read ([rendering effects](../../../rendering-effects.md)).
- **[Fires of other colours](../../../fire-colours.md)**, for artists. A reference view, `fires`.

## What was decided

In [decisions](../../../decisions.md). The card's trial settings gave a straight column that met the frame's top, so the bake differs from them
(`burning_rate` 0.75, `vorticity` 0.3, `velocity_random` 0.5). The small cones of the torch and the burner are streams of dots, not pictures. The wok's orange came from the camp fire's
sheet on six emitters. No shader changed.

Nothing in the simulation changed: no save, snapshot or hash. No Linux-only code was added, and Manifest is not touched.

## Exit criterion, as met

| Asked | Held to |
| --- | --- |
| Four fires filmed by night beside a wall | Each alone, 2560 x 1440, 12 s, on an RTX 5060 Ti |
| The lamp's colour is the flame's, nothing said twice | `flame:`, tested in the scene suite; a lamp with a `color` and a `flame` is refused |
| Cost as the camp fire's | Below |
| Other views unchanged | `effects`, `particles`, `lamps`, `hall`, `fire`, `fire-fine-rays` to the byte on lavapipe |

An RTX 5060 Ti at 2560 x 1440, offscreen, in Release, 600 frames, one run each on a machine not quiet, in ms. The camp fire's flames emitter alone, on the same quads, its material
changed: `soft-transparent` 0.123 to 0.125 for the camp fire's and all five of these, the frame 2.561 to 2.567. Each fire as built: torch 0.12, jet 0.09, wok 0.15, green 0.14.

## What is left

- The wok's flames do not go round its pan: J196 burns it anew.
- The wok's orange lamp cannot come and go with its licks; it is kept weak.
- The camp fire's sheet has two flaws, which a new bake would mend and move the `fire` views: its tongues end flat and bright at their feet (the green fire's are behind a log),
  and thin streaks with cross bars near its top show as faint short dashes in the green fire. No colours by heat or mixing of frames makes them; the colours only made them plain.
- A material edited with the game running colours its lamp at the scene's next load, and a colour typed for such a lamp in the Scene panel is not saved.
