---
title: 'Two-bone IK and look-at'
description: 'Feet, hands, heads and eyes on targets'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies:
        - p2-ft-j53-poses-cross-fades-and-layers
        - p2-ft-j56-the-character-controller
    references: null
---

Two-bone IK and look-at: feet on steps, hands on controls, heads and eyes that follow.

<!--more-->

## What it is

Feet on steps, hands on controls, heads and eyes that follow a target.

**Needs:** [J53](p2-ft-j53-poses-cross-fades-and-layers.md),
[J56](p2-ft-j56-the-character-controller.md)

**Touches:** —

**Design:** [characters](../../../characters.md#two-bone-ik-and-look-at), with what was decided as it was built.

## What was built

- **The ground grid:** `Physics::Character`'s `gridColumns`, `gridRows` and `gridSpacing`, and
  `Physics::CharacterGround`, found by a box swept down for each cell as the character's step ends and
  shown in snapshots ([physics](../../../physics.md#characters)).
- **The solve,** `source/engine/animation/src/PoseTargets.cpp`: limbs, feet with the body between them, and the
  look, in `PoseRig` after the layers and before the control rigs
  ([feet, hands and gaze](../../../animation.md#feet-hands-and-gaze)).
- **Its data:** a control file's `limbs` and `look`; its targets, `Animation::PoseTargetsComponent`, set by the game or
  by the console's `look` and `reach`.
- **A MetaHuman's gaze:** `BindControlRig` measures how far her rig's look controls turn each eye, and the look sets
  them.
- **Content:** a person made in Blender (`models/person.glb`, `scripts/make-test-models.py`), now the ground
  sample's walker too, with two steps, a landing and a ramp on its stroll.

## The exit criterion, as met

- **Reaches and stops:** the animation suite sends a leg to 336 goals in reach, each met within a tenth of a
  millimetre, and past its reach, nearer than it folds and beyond its swing, where it stops at its limits; a straight
  limb, a target on its root, a folded limb and a bone of no length; fades, at none the pose to the bit; and the
  look's limits, speed and fades, by joints and by a control rig, beside a line whose jaw is the same to the bit.
- **The stride:** the ground sample's walker crosses its steps, landing and ramp with neither sole ever more than
  a twentieth of a millimetre in what is under it, and a planted one above it by 11 mm on average and 12 cm, one
  step's rise, at most. A strip narrower than a cell lifts the foot over it (the animation suite), and the grid
  finds one a centimetre wide (the physics suite), on a turning deck too.
- **Reference views:** `ground-steps` and `ground-ramp`, the walker on its steps and its ramp, and `targets`, a seated
  figure and a standing one looking at a ball, the seated one's hand on a lever.

By hand, on Betty's cooked model: her neck, head and eyes follow a target, her lids with her eyes, and her jaw opens
beside it.

## Not checked

The time the grid's sweeps and the solve take: other lanes were building. The walker's grid is 52 sweeps a step. A
foot holds no place of its own, so what a blend slides it, it still slides.
