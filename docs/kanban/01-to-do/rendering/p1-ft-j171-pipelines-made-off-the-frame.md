---
title: 'Pipelines made off the frame'
description: 'No frame waits for a shader'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: []
    references:
        - p2-ft-j170-slow-frames-say-why
        - p6-ft-j136g-ground-in-many-tiles
---

A program's variant is compiled by the driver when it is first drawn, on the thread that draws. That took 0.5 to 2.1 s each on an RTX 5070 Ti, at the
start and in the middle of a flight over [clusters](../../../terrain.md#clusters). Asked for by the user on 2026-12-28.

<!--more-->

## What remains

- **On workers,** several at once where the driver allows it.
- **Until it is ready** a draw is in none of the frame's passes, its shadow included, and then [fades in](../../../rendering.md#fading-in-what-loads-late). A
  [stand-in](../../../rendering.md#a-stand-in-and-what-it-stands-for) stays until all it stands for is ready.
- **Asked for early:** as a scene, a group or a model loads, by the materials it has.
- **A pipeline cache of our own** in the user's directories, kept between runs, since the engine has none: written whole, checked, and thrown away when it is damaged or
  the driver is another.
- **A run whose frames must be the same every time** waits for them, so that no reference view changes.
- **Hot reload** still replaces all of a program's pipelines or none.

**Done when** the ground of `scripts/make-wide-ground.py` is crossed from a cold cache with no frame late for a pipeline, and a second start makes none anew.
