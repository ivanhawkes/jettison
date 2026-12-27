---
title: 'Terrain'
description: 'A height field drawn, streamed and stood on'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ep-j136-ground-plants-and-water
---

Ground from a height field: drawn near and far, streamed, and walked and driven on.

<!--more-->

## What remains

- **Drawing:** the ground in patches, finer near the camera, with no cracks between them and no popping, the far ones
  from the coarse levels of the field.
- **Materials** painted and blended (asked for by the user, 2026-12-27), each of the
  [library's](../../../rendering.md#the-material-library), with the triplanar mapping cliffs need:
  - each tile lists its materials (grass, gravel, rock), and every point of its ground has a weight for each, a few of
    them at once, so one runs into the next across a cell and from cell to cell with no seam;
  - the weights are masks of their own resolution, finer than the heights where wanted, and not the vertices' own: a
    patch far off has fewer vertices, and paint held on them would shift as it changes level;
  - a blend may go by the materials' own relief, so gravel shows in the low places of the grass and the edge is not a
    smear;
  - slope and height may give a first weight, which paint overrides;
  - painted in Blender, as vertex colours or as an image, and cooked to the masks, by the rule that [Blender is the
    content tool](../../../decisions.md#process);
  - the strongest material names the surface, for [footsteps](../audio-and-animation/p4-ft-j142-footsteps-by-surface.md)
    and wheels.
- **Physics:** a height-field shape in Jolt, the same in every build, as every shape is.
- **Streaming**, by [the design](../../../streaming-a-world.md): a tile is a piece. What is drawn streams by the
  camera. Its collision is all held from the start, some 45 MB for 4 km square at a sample a metre, until a game's
  ground outgrows that.
- **Steering** leaves the ground out ([J161](../../03-done/simulation/p3-ft-j161-ground-that-steering-does-not-go-round.md)).
- **Rays:** a coarse mesh of it in the ray structures, near the camera.
- **Planets:** a flat field, or one wrapped on a sphere to land on? The game that asks decides, and it changes the
  most.

**Done when** the first game's ground is drawn and driven on within its budget.
