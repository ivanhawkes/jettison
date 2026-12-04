---
title: 'Deform pass reads weighed shapes only'
description: 'Only the weighed shapes'' deltas are read'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j81-riglogic-and-dna-in-the-engine
---

The deform pass reading only the weighed shapes' deltas, J81c, J81's third step.

<!--more-->

A model's morph targets, still read by vertex (`Render::MorphTargets`), are laid out on the device
by target (`PackMorph`): each target's run of deltas, rising by vertex, the delta's first word its
vertex. `PlanDeforms` puts a morphed draw's weighed shapes, those of a weight not 0, in the skin
palette, each its target as bits and its weight (`DeformRange::weighed`, the push constants'
`weighed`), and a draw that weighs none is not morphed. `deform.comp`'s `Morph`: each invocation of
a workgroup binary-searches one weighed shape's run for the group's first vertex, and the group adds
each shape's deltas for its 64 vertices in shared memory, a shape at a time in target order. The
cooked file is unchanged, so nothing is cooked again.

**Decided:** by target on the device with a search per workgroup, not a per-vertex mask over the old
layout, whose scan still reads a word a delta, nor a table of each shape's start in each workgroup,
which a model of many shapes over many vertices would make larger than its deltas; shared memory and
barriers, not float atomics, so the sums are in one order every run. Exit criterion as met: on the
RTX 5060 Ti at 1920 × 1080 in Release, Betty's deform pass with one shape weighed went from 0.828 to
0.036 ms for one and from 2.746 to 0.102 ms for four, with forty from 0.827 to 0.053 and from 2.743
to 0.137 ms, and with none from 0.039 to 0.029 and from 0.130 to 0.088 ms ([its deform
cost](../../../characters.md#a-metahuman-from-its-dna)); the render suite deforms on lavapipe a face
with every third weight 0 and a skinned model of three workgroups weighing two of its three shapes,
every vertex within the test's tolerance of the CPU's sum, and holds each weighed shape's target and
weight in the palette; all 51 reference views unchanged to the pixel on lavapipe ([the deform
pass](../../../rendering.md#the-deform-pass))
