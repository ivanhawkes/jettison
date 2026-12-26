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
- **Materials** blended by masks and by slope, each of the [library's](../../../rendering.md#the-material-library),
  with the triplanar mapping cliffs need.
- **Physics:** a height-field shape in Jolt, the same in every build, as every shape is.
- **Streaming.** Assets load as a scene is entered, and open-world streaming is [out by design](../../../scope.md).
  Ground kilometres across would change that decision, which is the user's.
- **Rays:** a coarse mesh of it in the ray structures, near the camera.
- **Planets:** a flat field, or one wrapped on a sphere to land on? The game that asks decides, and it changes the
  most.

**Done when** the first game's ground is drawn and driven on within its budget.
