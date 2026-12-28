---
title: 'A wood''s own light'
description: 'The sky dimmed by the leaves above'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-is-j178-merged-trees-let-too-much-light-in
    references:
        - p4-ep-j135-bounced-light
        - p6-ep-j136-ground-plants-and-water
        - p2-ft-j173-trees-from-parts
---

Under trees the sky's light is what the leaves above let down, and not the open sky.

<!--more-->

The shade in the sample's wood has some eight times the light it should, and so looks flat and blue. Why, what was tried and what each cost is in
[how a wood is lit](../../../forest-light.md).

## What remains

- **An image a cluster** of its canopy: how much leaf stands over each place, and between what heights. The cook makes it where the cluster says its trees, and the sample's list of trees as it loads.
- **One function** gives a place's light from the sky and from below by it, by the formula that was tried, and the sky's cubes are read through it. It is the one way in that
  [J135a](p4-ft-j135a-rooms-lit-by-probes.md) starts with, so whichever comes first makes it. What a leaf mirrors is dimmed too, and a leaf takes light from both its sides.
- **Read once a pixel,** beside ambient occlusion, and not for each leaf drawn.
- **Occlusion under trees** by the screen's samples, or by fewer rays: judged by eye with the term on.
- **The plants' darkening at the root** looked at again under trees.
- **The sample's exposure:** its `least` comes down from 6 to some 4.5.

**Done when** the wood within is within a factor of two of the Cycles reference by its leaves, floor and trunks; the views with no trees are the same to the byte; ambient occlusion and the term together are 1.5 ms
within at 2560x1440 on the RTX 5060 Ti, a target; and it is the same with ray tracing off.
