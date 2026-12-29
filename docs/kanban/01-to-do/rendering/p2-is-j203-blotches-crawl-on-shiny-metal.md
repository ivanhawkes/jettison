---
title: 'Blotches crawl on shiny metal'
description: 'Noise in the glossy reflections of thin metal'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ft-j49c-glossy-reflections-denoised
        - p4-ft-j135a-rooms-lit-by-probes
        - p2-is-j202-a-films-dither-is-a-grid
---

[Glossy reflections](../../../rendering.md#glossy-reflections) leave blotches that crawl along thin, bright metal.

<!--more-->

## What is wrong

The user saw it in the corridor's film (2026-12-29): the handrail most, the inside of the door's frame, and a switch. A few leaves of the pot plants glint and flicker, perhaps for the same reason.

The rail at 2 s of `sequence two-rooms`, 3840 x 2160, `--best`, RTX 5070 Ti. Crawl is how far a picture is from the mean of the two beside it, in levels of 255, over a box about the rail:

| Glossy reflections | Left rail | Right rail |
| --- | --- | --- |
| Off | 0.66 | 0.88 |
| `on`, 8 samples a picture | 3.36 | 3.66 |
| `high`, 8 samples a picture, as the film | 2.20 | 2.31 |
| `high`, 1 sample a picture, as in play | 1.09 | 1.72 |

**Eight samples a picture are worse than one,** where their mean should be better: a fault of its own. The blotches have a weave in them that is not there with one.

**What is met by few rays:** a rail is a thin bright line, so in rough metal beside it one ray in many finds it. The limit was known ([what is left of the noise](../../../rendering.md#glossy-reflections)), at three to five levels on a wall; on metal it is more, as nothing hides it.

## What remains

- **The samples of a picture:** why they are worse, and mended first. The ray sequence, the history's length and its worth all go by the frame, and a sample is one.
- **The noise itself,** the cheapest that does it: the room's probes in place of the rays where the lobe is wide or the tile's noise is high, now that there are probes; a lower bound on one ray's light; neighbours' rays shared by what they found.
- **The look kept:** the groove behind the rail has a glow by reflection that is right and is lost with the setting off.

**Done when** the rail's crawl at `high` is within a half of a level of the setting off, in a film and in play, the `reflections-glossy` and `reflections-high` benches look as they did or better, the cost is no more, and the user finds the corridor clean.
