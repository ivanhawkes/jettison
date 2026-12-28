---
title: 'A wood''s own light'
description: 'The sky dimmed by the leaves above'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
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

The shade in the sample's wood had some eight times the light it should, and so looked flat and blue. Why, what was tried and what each cost is in
[how a wood is lit](../../../forest-light.md).

## As built

[Light under trees](../../../rendering.md#light-under-trees) is how it works, and [what it comes to](../../../forest-light.md#what-was-built) beside the references.

**Decided,** otherwise than the card had it:

- **The canopy is drawn at run time from the trees that stand,** and is no image a cluster from the cook. A felled or added tree changes the light, the wood that a command brings and takes away works, and no cluster's join can show.
- **The way to the camera counts** (`SeenShelter`): by the leaves above a place alone, a wood from above and from outside came out darker than paths have it.
- **One level.** Under trees occlusion is by the screen's samples whatever the card. The costly level is [J179](../../01-to-do/rendering/p6-ft-j179-a-volume-of-light.md)'s.
- **A plant's darkening at its root** stays: it is the plants' own shade on each other, which the canopy does not have in it. The share a tree's leaf loses to its neighbours is not laid on plants.
- **The sky's cubes** are made nits after the shelter and not before. The other way round, a compiler rounded a step differently on grass with no tree in the scene.
- **The sample's exposure** goes down to EV 4.5. The cave and the tunnel do not reach it and are the same to the byte.

**Met,** at 2560x1440 on the RTX 5060 Ti:

- Occlusion, the canopy's copy and the light's own share of the opaque pass are some 1.5 ms within, where occlusion alone was 5.1.
- Within, the leaves have 4.7 nits and the floor 1.8, for Cycles' 4.6 and 1.3. From above the wood is within a tenth of what paths have, strip by strip.
- Pictures and parts agree to 4% from above, strip by strip. From outside they are up to 9% brighter where the tops stand before the sky; whether they were before this was not looked at.
- Views with no trees, the hill with grass, ground cover, the cave, its mouth, the tunnel and its road, are the same to the byte on the card, and cost the same.
- With ray tracing off the wood is lit the same, as it is with `--no-meshlets`.

**Not met:** from outside, across level ground, the lower crowns are a fifth to a quarter darker than paths have them. And a trunk within is 2.2 times what Cycles has, for the factor of two asked; it is 1.3 times what the engine's own paths have, and the two references differ by 1.7.
