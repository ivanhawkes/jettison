---
title: 'A ball light for every day'
description: 'A cheap level for shaped lamps beside the dear one'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies: null
    references:
        - p4-ep-j133-decorated-station-interiors
        - p2-ft-j133c-light-shapes-profiles-patterns
---

A cheap level for shaped lamps beside the dear one.

<!--more-->

## Why now

A ball takes 0.51 to 0.87 ms of a full screen at 1440p on an RTX 5060 Ti ([measured](../../../rendering.md#light-shapes)), the most of the shapes. The user approved a cheaper level beside it (2026-12-29).

## What was built

- **An everyday ball** (`light_shapes.glsl`): its light on a matt surface and its highlight each in closed form. How it is lit, what it costs and where it differs are in
  [light shapes](../../../rendering.md#light-shapes). The card's way, a point of the ball with a widened lobe, was built first and dropped: it lost the skirts of a
  highlight, seen as a missing glow round a lamp's mirror image in the `leaves` view.
- **Its test** (`LightShapeTests.cpp`) has the skirts, and views all round a surface: a first closed form lit what rays met of the lounge's plants far too brightly, seen from beside the lamp. The
  shapes' other checks had a tolerance that let through anything small, and hold now that it does not.
- **The level goes by `render.softShadows`**, on the light list, for surfaces, smoke, probes and what a ray hits alike.
- **No setting was made, and a small ball has no rule of its own**: measured, and settled in the [decisions](../../../decisions.md#rendering).
- **Tubes and panels keep their one level**: at most 0.15 ms a light would be saved.

## Exit criterion, met

- **It costs no more than half of the full one**: over a whole view at 1440p, 0.16 ms a light beside 0.47 and 0.75 (near by) on an RTX 5060 Ti, and 0.08 beside 0.24 and 0.37 on
  an RTX 5070 Ti. Rough figures: other lanes were building beside them.
- **The two side by side** on a rough floor, a polished one and steel, with a ball 0.2 m across 0.3 m over them: the worst pixel is 4, 19 and 14 of 255 apart, at the
  highlight's rim.
- **A scene with no shaped lamp is the same to the byte**: sixteen views with lamps, fires, skin, hair, decals and haze, before and after, on the RTX 5070 Ti. So is the full ball, in
  `light-shapes`, `leaves` and the two rooms with soft shadows on.
- **Seven reference views were redrawn**, `leaves` and the six of the two rooms, which have a ball and no soft shadows. With the full ball forced on, each was its old reference.

## After: a hang of NVIDIA's driver

With this change the two rooms lost the device on both cards (driver 620.85.02, Xid 109), every time. What it takes and the mend are in the [decisions](../../../decisions.md#rendering).

- **By trial**, a program or a part of the scene at a time: `probe_fill` alone hangs, and not with this card's shaders put back, no posed mesh, every lamp a point, or none casting shadows. It is not the leaves.
- **Proved** by five runs of the two rooms on an RTX 5070 Ti without a loss. Twenty-one reference views that rays light were the same to the byte with the mend and without.
- **For a report to NVIDIA**, should one be wanted: the program that hangs, one that hangs with every loop held to a constant, one that runs, and the edit between them, on the workstation in
  `~/projects/jettison/build/reports/nvidia-probe-fill`. Nothing was sent.
- **The guard** is a scene of every pair of a kind of hit and a shape of lamp, which the smoke test draws on real cards ([its runs](../../../build-and-gates.md#every-kind-of-hit)). It hangs on this card's
  commit and not on the mend. That each pair is reached was counted, by a print from each place a hit is lit: all 84 for each level of the ball with sharp reflections, and all 105 with glossy
  ones. The first layout had flat mirrors, whose pane was seen to meet two kinds of the six; a ball for each program meets them all. The commits before this card's, 16cc455d and 0d24074a, passed
  a first layout of the scene, once each.
- **Lavapipe crashes on that scene** (Mesa 26.2.5), older than the mend and in its own compiled code: a sharp mirror of the triplanar program beside another, with a textured
  triplanar box seen in them, whose three texture reads are by an index that is not uniform. With a constant index it runs. The program is valid, and GPU-assisted validation of the
  scene on an RTX 5070 Ti says nothing. The least case is in `~/projects/jettison/build/reports/lavapipe-every-hit`.

**Feature doc:** [light shapes](../../../rendering.md#light-shapes).
