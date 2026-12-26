---
title: 'Decals'
description: 'Markings, scorches and grime laid on surfaces'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j133-decorated-station-interiors
        - p2-ft-j133c-light-shapes-profiles-patterns
---

Markings, scorches, leaks and grime laid over whatever surfaces they fall on.

<!--more-->

## Why now

They were out of [scope](../../../scope.md#rendering) for one reason, that no game needed them, and not for a fault in
them. The user wants them (2026-12-27). Nothing in the renderer stands in the way: clustered forward shading suits
them, as they are listed by cluster as the lights are, and the [bindless
table](../../../rendering.md#materials-and-programs) holds their textures.

A model's own markings stay in its mesh, by its `decal` [coordinate
set](../../../rendering.md#texture-coordinate-sets). This is for what crosses kit pieces, differs from one copy of a
model to the next, or is put down in play.

## What remains

- **A decal** is an entity: a box, a material and an order. It moves with what it is attached to, so a hull carries
  its own.
- **Drawing:** each box is assigned to the clusters, and the lit programs mix it into the base colour, normal,
  roughness, metalness and glow before any light is added, so it is lit, shadowed and mirrored as the surface is.
- **Edges:** the texture's level is worked out from the surface, not from neighbouring pixels, or a line shows round
  each box.
- **Limits:** a surface may refuse decals, and one facing too far from the box's axis takes none, so they do not smear
  down sides.
- **Put down in play:** a pool with a most, the oldest fading out.
- **To settle:** whether what a ray hits shows them. The clusters cover the view alone, so a hit would walk a list, as
  it does the lights'. Without it a marking is missing from a mirror.

**Done when** the corridor has a deck stripe over several kit pieces, a number on a door that slides and a scorch over
a corner; a frame with none costs what it did and is the same to the byte; and a hundred in view are measured.
