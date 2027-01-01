---
title: 'Plants by the water'
description: 'Reeds, weed, dead ground, and a shore to bathe at'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-01'
    due: null
    dependencies: null
    references:
        - p6-ep-j136-ground-plants-and-water
---

What grows in a lake, at its shore and round a poisoned pool, and what stays out of it.

<!--more-->

## What was built

How it works is in [terrain](../../../terrain.md#water), for artists in [painting ground](../../../painting-ground.md#plants-by-water), and why in [decisions](../../../decisions.md).

- **A terrain says where its water is:** bounds, a height and a kind, fresh, brackish, salt or barren. The game draws its lake from it.
- **A plant says what water it wants,** by depth, by how far from the shore and by kind. One that says nothing keeps to dry land.
- **Dead ground round barren water,** 4 m unless it says, for every plant; and laid of a material if it names one, so that it looks dead. It takes no image, unless the material is a tile's fifth.
- **Twelve kinds of plant a terrain** for eight, since the sample needed nine. A pixel of ground reads no more than before.
- **The ground sample:** its lake is there from the start (the user's), with reeds on its shore and weed on its bed.

**Tested** by the cook's suite: each rule fails its test when it is taken out (depth, shore, kind, dry land's default, the bounds, the ring's reach in height); two lakes at two heights, low dry ground beside one, each kind against each, a barren pool nearer than a
fresh lake, a marsh cut by the ring, 0, the ground laid, the refusals and the warning.

**The user saw** the lake before and after, and the lake as a barren pool (`build/show/2027-01-01-plants-by-the-water`), liked the reeds that stand before the lake in `lake-shore`, and asked for what follows, which is built:

- **Sizes:** four shapes of reed and of long grass and three of weed, young, full, sparse and broken, blades shorter at a tuft's edge; `young` in a plant's file makes most of them small and their edge low. Stems with seed heads are crossed, so no head floats.
- **Weed olive,** and redder in its file than it looks, since the water takes the red out.
- **No ring round the lake:** the wet edge is a picture made from the heights and noise, fainter on turf, with no inner line.
- **Reeds to 150 m,** and painted in two places on the far bank.
- **Two ways in** over sand, by the road and on the south-west shore, in [the sample](../../../sample-game.md#the-lake). The suite has walkers' ways from the start down both to where the water is a metre deep.
- **[A sludge pool](../../../sample-game.md#the-sludge-pool)** 20 m across, and dead ground that is uneven for every pool.

**No pinned hash moved.** The pool was 6 m further north at first and moved one, a drive over the swells beside it, by 0.05 mm: [decisions](../../../decisions.md) has why.

**What it costs in memory,** by the images' sizes with all their levels in: sand 12 MiB, the pool's pictures and the lake's wet edge 8.3, the dead earth none, as it is the dirt's images; the nine new models some 90 KB on disk. In time, as rough figures, [the sample](../../../sample-game.md#the-lake) has the reeds'; the long grass's new shapes are 0.03 ms.

**Approved by the user** (2027-01-01) from `build/show/2027-01-01-plants-by-the-water-second-take`, and the reference views recorded: fifteen of the ground sample's sixteen, all but `ground-course`, each the same to the pixel as they were shown. `ground-lake` and `ground-bridge` moved by the lake, `ground-truck` by a boulder on
its far shore, `ground-cover` and `ground-tunnel` by the dead ground round the pool too, and the rest by the long grass and by two tiles whose meshes are cut anew. `ground` moved by 3 steps of 255 at most, in its lower part.

Quiet timings of the lake, the pool and the long grass go to [the sample](../../../sample-game.md#the-lake) as they are taken; those there now are rough.

**Two faults seen in the pictures are the water's,** and on [its card](../../02-in-progress/rendering/p6-ft-j136e-water.md). With the ripples off, the marbling in the weed from low over the water is upright stripes: the bed there is below the picture's edge, whose last row is drawn out. And the weed's straight edges over the near rock go
when the camera moves aside: the rock hides the bed from the search on the screen. The faint lines by the rock in the barren pool were not looked into.

[A tree that smothers what grows beneath it](../../01-to-do/rendering/p2-ft-j223c-plants-that-smother-others.md) can use the ring's falling off, and [biomes](../../02-in-progress/rendering/p2-ft-j223a-biomes-on-the-ground.md) make the limit of kinds a tile's.

**Done when** it is built, and the user has approved the shore, the pool and a way into the water from pictures.
