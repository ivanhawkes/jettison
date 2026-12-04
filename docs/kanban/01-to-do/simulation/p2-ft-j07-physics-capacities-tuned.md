---
title: 'Physics capacities tuned'
description: 'Capacities tuned against real traffic'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

The physics world's capacities, which are guesses, tuned against real traffic.

<!--more-->

## What remains

| Feature | Why |
| --- | --- |
| Capacities tuned against real traffic | The defaults are guesses. |

## What exists

Shapes are Box, Sphere, Capsule, Cylinder, ConvexHull, Mesh and Compound, each
placed in its body by an offset and a turn; a mesh, or a compound with one, is for static and
kinematic bodies only (`source/engine/physics/include/jettison/physics/Shape.h`).
`PhysicsWorld::CastRay` and `CastShape` return the first hit, `CastRayAll` and `CastShapeAll` every
body, and `Overlap` and `OverlapSphere` every body a shape overlaps; a cast's hit names the part of
a compound it met (`CastHit::part`). A game's collision layers are `Physics::LayerDefinition`s,
loaded as definitions and defined with `PhysicsWorld::DefineLayers`; a body is put in one, and in a
group whose bodies never meet, by its `Body` (`layer`, `group`), and a cast or overlap is cast as a
layer (`CastOptions::layer`), a snapshot pick too (`PickOptions::layer`); steering keeps clear only
of what its vehicle's layer and group would meet. A world's step runs on
`JPH::JobSystemSingleThreaded`,
or on a `JPH::JobSystemThreadPool` of `PhysicsSettings::threads`
([J72](../../03-done/runtime-and-platform/p2-ft-j72-the-cpu-frame.md)). The capacities are
`maxBodies`
8192, `maxBodyPairs` 32768 and `maxContactConstraints` 16384 (`PhysicsWorld.h`).

**Feature doc:** [physics](../../../physics.md).
