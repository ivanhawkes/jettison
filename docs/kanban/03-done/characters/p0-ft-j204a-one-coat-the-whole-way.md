---
title: 'One coat the whole way'
description: 'A garment from Blender to the frame'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: '2026-12-30'
    due: null
    dependencies: null
    references:
        - p0-ep-j204-cloth-on-characters
---

One garment, from the file Blender wrote to the walking figure in the frame, to settle what a garment is in a file.

<!--more-->

**Design:** [clothes](../../../characters.md#clothes), as built.

## What was built

- **The way out of Blender**, `addons/jettison_clothes.py`: a mesh marked as a garment, its looseness a vertex group to paint, rods
  stood on the bones for it to lie on, and all of it put into what Blender's own exporter writes, with the artist's file left as it was.
- **The file**, read and checked at the cook and at a load alike (`Geometry::Garment`): the mark, `_FREE`, `_PATTERN` and the
  `capsule-` empties. `follows` and `layer` have their names and are refused as not built.
- **The solver**, `Animation::StepGarments`, the trial's, a wearer to a task on the worker pool once each is placed.
- **The drawing** is the skin's: a free vertex is one more joint, so the depth, the shadows, the rays and the motion vectors needed nothing.
- **Four cloths** in the engine's assets, wool, silk, leather and canvas, read again as they are saved.
- **Content:** `models/person-in-coat.glb` (`scripts/make-coat.py`), `scene/coat.yaml` with `sequence coat`, and the reference view `coat`.

## What was found

- **A garment put on where the skin has it can be caught for good.** On someone met running, the legs are through the cloth
  at the first frame, and it settled on the wrong side of them: 7 cm deep and stretched four times over for the whole run, in every
  cloth. The trial began from standing and never met it. It is put on from the shape it was cut in, the body
  moved from there over 16 steps, and is then under 1 cm from its first frame.
- **A flat triangle dips into a round leg** by its diagonal squared over eight times the radius, 6 mm on this coat, more than wool's
  thickness. The solver adds that itself: the deepest any cloth goes into a rod, in a walk, a run and a sharp turn, went from 10 mm to 4.
- **The rods must hold the body.** The trial's thighs were 1 cm thinner than the leg's corners, and the hips 12 mm short of
  theirs, which showed as blue through the coat. Nothing says so yet: the import does ([J204b](../../01-to-do/characters/p0-ft-j204b-garments-brought-in-by-blender.md)).

## The exit criterion, as met

- **The film**, `sequence coat` recorded, shows the coat through a walk, a run, a sharp turn, a stop, a turn about and a seat, from the
  file Blender wrote, in a mirror and with its shadow.
- **The suites:** the animation suite holds the coat to 1 cm of the legs through all of it, against 5 cm and more with no cloth, and to the
  same bits for the same motion; the scene suite has eight coats alike on the workers and off, and none on a model with no garment;
  the geometry suite has the coat the same before and after the cook, and each refusal.
- **What was there is as it was:** no world hash moved, and of the reference views eight with skinned models differ by 0. The rest
  were not run.
- **Not measured:** what it costs on a quiet machine ([J204d](../../01-to-do/characters/p0-ft-j204d-cloth-what-it-costs.md)). What it does not do
  yet is listed [with the design](../../../characters.md#clothes).
