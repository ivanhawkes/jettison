---
title: 'Correctives driven by the pose'
description: 'Shape weights from joint rotations'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j53-poses-cross-fades-and-layers
        - p2-ft-j76-a-metahuman-through-the-pipeline
    references: null
---

Shape weights from joint rotations by radial basis functions.

<!--more-->

## What it is

Shape weights from joint rotations by radial basis functions, so poses the engine makes keep their
correctives; for characters that are not MetaHumans, whose correctives J81 evaluates.

**Needs:** [J53](../../03-done/characters/p2-ft-j53-poses-cross-fades-and-layers.md),
[J76](../../03-done/characters/p2-ft-j76-a-metahuman-through-the-pipeline.md)

**Touches:** —

**Design:** [characters](../../../characters.md#stages), each stage's exit criterion.
