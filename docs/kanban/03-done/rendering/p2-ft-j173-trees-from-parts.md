---
title: 'Trees from parts'
description: 'A tree of a few branches placed many times'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies:
        - p6-ft-j136i-cliffs-holes-and-caves
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136b-plants-by-the-thousand
        - p6-ft-j136d-far-stand-ins-for-plants
---

The first tree, made in Blender, and a wood of it on the sample's hills.

<!--more-->

Asked for by the user, to follow the holes and tunnels (J136i). What others do and which tools there are is in [trees](../../../trees.md).

## What is built

**Step 1, the tree** (2026-12-28): a beech of a trunk on 12 bones and three branches placed 310 times, made by `scripts/make-tree-models.py`. Its parts, its counts
and what is wrong with it are in [trees](../../../trees.md#the-first-tree). It was drawn by what the engine had, an entity a branch, from a scene group.

**Step 2,** settled with the lead on 2026-12-28 and built in this order: leaves far off; the file, the cook and still trees; a wood of a thousand with rays and
shadows, and its first costs; wind; solid trunks. Built so far:

- **Leaves far off** (2026-12-28): a model may say in the file beside it that it is leaves, and its meshlets then keep a crown whole
  ([the page file](../../../rendering.md#the-meshlet-page-file)). The crown is fuller and domed, and a leaf has ten triangles.
- **The file, the cook and still trees** (2026-12-28): [a tree's file](../../../trees.md#a-trees-file) and [how it is drawn](../../../rendering.md#trees), and the sun's light
  through a leaf. Two things are simpler than they were proposed:
  - **No file of its own.** The proposal had a binary `.tree` beside a model a part. A cooked tree is one GLB, whose parts are in a second scene by glTF's own extension for
    instances, so there is no format to read, check or keep, and every reader of models takes it.
  - **No `TreeRenderer`, compute pass or indirect draw.** The meshlets' task stage already culls on the GPU, so a tree's part is drawn by a row a place through the stages every model goes
    through, with their occlusion, shadows, streaming and motion.
- **The wood and its first costs** (2026-12-28): [the sample's wood](../../../sample-game.md#the-wood), away until it is asked for, since with it two of the sample's reference views
  had not finished on the CPU after seven minutes. No pinned hash moved. It was some six to fourteen times over the budget.
- **Wind** (2026-12-28), and what a vertex hands on cut to what is read, a cut twice as coarse and leaves' tangents found at the pixel.
- **Solid trunks** (2026-12-28): one capsule a tree, all one static body, and a test in which the rover is stopped by one.
- **A tree's own rays** start clear of its far mesh by how large that one's leaves are, for ambient occlusion as for shadows. Without it the trunk's foot and many leaves were black.

## What is settled

- **Rays** meet one merged shape a kind, of some 30,000 triangles and at rest. It serves the sun's shadows, ambient occlusion and mirrors, and does not sway. Where shadows are by
  maps, it goes into the cascades.
- **Wind** is one rule that every vertex asks, with no bones ([rendering](../../../rendering.md#trees)), settled with the lead on 2026-12-28 in place of bones posed by the CPU.
- **The budget,** at 2560x1440 on the RTX 5060 Ti: 4 ms standing in the wood of a thousand, prepass, opaque and shadows together, a target that may be missed. The 2.5 ms from 30 m up at its
  edge is [J136d](../../01-to-do/rendering/p6-ft-j136d-far-stand-ins-for-plants.md)'s.
- **Where they stand** is the sample's own list for now, by whole numbers from a seed. The terrain's way to say it is
  [J136b](../../01-to-do/rendering/p6-ft-j136b-plants-by-the-thousand.md)'s.

## The cost, accepted

A frame standing in the wood of a thousand takes 13.2 ms, and 4.3 with no trees in view ([light under trees](../../../rendering.md#light-under-trees)), so the wood is well over the 4 ms set for it.
The user has it as good enough for now (2026-12-28), as the wood and its branches are denser than a game's view of one is likely to be.

More was taken since, by [J136d](../../01-to-do/rendering/p6-ft-j136d-far-stand-ins-for-plants.md): the leaves' tint, the prepass's object, history and fade, and the place, none of which a vertex hands on now ([measured](../../../rendering.md#trees)). The rest is
the triangles themselves, of which there are more than pixels lit by them.

**Done when** the rover drives through a wood of a thousand such trees and is stopped by a trunk, they sway with no trails, a tree's parts are
stored once, and the wood within is drawn as near the budget as is sound. Far off is J136d's, whose test tree this is.
