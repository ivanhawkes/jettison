---
title: 'Ground that steering does not go round'
description: 'A floor is no ball to be turned aside from'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-dl-j154-streaming-a-world-designed
        - p6-ft-j136a-terrain
        - p3-ft-j152-wheeled-vehicles
---

A vehicle that steers itself can go about on a floor, where now it is turned aside from the floor's middle.

<!--more-->

## What exists

[Steering](../../../ai.md#steering) takes every body near as the sphere that holds its shape. That is right for a rock
or a hull. The ground sample's floor is 400 m across, so its sphere is 283 m in radius and all that stands on it is
inside. A vehicle steered there is always about to hit the floor, whichever way it goes.

The widest shape defined, sensors and all, also widens every vehicle's search (`PhysicsWorld::LargestShapeRadius`), so
one tile of ground makes each look at all there is for hundreds of metres.

## What remains

- **A layer that steering does not go round**, said by one field of the
  [layer's definition](../../../physics.md#layers-and-groups). Vehicles still meet it. Definitions are not saved, so no
  save changes.
- **The search** widened by the widest body steering would go round, in place of the widest shape there is.
- **What keeps a vehicle off a hillside** is not this card's: a walker has its
  [navigation mesh](p3-ft-j156-navigation-meshes.md), and a flyer may cast ahead once a game asks.

**Done when** a vehicle in the `ai` suite steers across a wide floor, round a crate on it, to the other side, where
today it does not; and the hashes pinned for steering in open space have not moved.
