---
title: 'Ground that steering does not go round'
description: 'A floor is no ball to be turned aside from'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references:
        - p2-dl-j154-streaming-a-world-designed
        - p6-ft-j136a-terrain
        - p3-ft-j152-wheeled-vehicles
---

A vehicle that steers itself can go about on a floor, where now it is turned aside from the floor's middle.

<!--more-->

## What was built

- **`LayerDefinition::steeredRound`** ([layers](../../../physics.md#layers-and-groups)), true unless the game
  says otherwise. [Steering](../../../ai.md#steering) takes no body of a layer with it false as an obstacle
  or a neighbour. Collision is untouched, and definitions are not saved, so no save changed.
- **The search**, where a layer is not steered round, is widened by the widest body the vehicle's local
  frame holds that steering would go round, sensors left out, found from the bodies each step. Where
  every layer is steered round it is widened by the widest shape defined, as before, with no scan.

## What was decided

In [decisions](../../../decisions.md). By bodies and not shapes: a maximum over the registry's bodies
does not depend on the order anything was defined or made in. A destination kept clear by its shape
still sweeps the shape against such a layer: a shape swept is not a sphere. What keeps a vehicle off a
hillside is not this: a walker has its [navigation mesh](../../01-to-do/simulation/p3-ft-j156-navigation-meshes.md),
and a flyer may cast ahead once a game asks.

## Exit criterion met

The `ai` suite's "a ship steered across a wide floor goes round a crate on it to the other side": before the
change it ended 453 m from its destination and never arrived; now it arrives, round the crate, touching
nothing. The suite's pinned flight hashes did not move.
