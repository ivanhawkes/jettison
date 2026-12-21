---
title: 'Physics capacities tuned'
description: 'Capacities tuned against real traffic'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-22'
    due: null
    dependencies: null
    references: null
---

The physics world's capacities, which are guesses, tuned against real traffic.

<!--more-->

## What was built

The capacities were measured, not changed: the defaults (8,192 bodies, 32,768 body pairs, 16,384
contact constraints, now `kDefaultMaxBodies` and its two in `PhysicsWorld.h`) are what the rule
below gives, and `PhysicsSettings` already let a game set its own (`PhysicsWorld::Attach`).

**The rule:** four times the most any of the engine's own consumers used of each capacity, rounded up
to a power of two.

**The peaks** (a throwaway counter patched into Jolt, at each step's end, for one frame's world; the
table is in [physics: capacities](../../../physics.md#capacities)): the physics suite's heap of 1,000
bodies, 1,000 bodies, 8,051 body pairs and 3,425 contacts; the belt benchmark, 2,000 bodies; the
other engine suites at most 40 bodies, 96 pairs and 65 contacts; Manifest's client on `trading`,
`stargates` and `governance` for 216,000 frames each, one body in a frame's world (two with the player
flying), no pairs, no contacts, in up to 68 frame worlds; Manifest's `space`, `travel` and `fixture`
suites at most 25 bodies, 4 pairs and 3 contacts, in up to 204 frame worlds. 4 x 2,000 = 8,000 gives
8,192; 4 x 8,051 gives 32,768; 4 x 3,425 gives 16,384, as the guesses were.

**Built:** the named defaults and their rule in the header; a physics test that steps the heap with a
quarter of each default to the same state as the defaults ("the default capacities hold the heap of
1,000 bodies four times over"); [physics: capacities](../../../physics.md#capacities).

**Decided:** the engine's defaults stay, being the rule's result for its own consumers; a game whose
frames are small sets its own, since a world's cost is its capacities, 0.66 MB a frame at the defaults
and 0.09 MB with 256 bodies, 1,024 pairs and 512 contacts. Jolt keeps the pairs and the manifolds in
one pool, so a pair count past `maxBodyPairs` does not by itself overflow it.

**For Manifest** (its `AttachSpace` calls `PhysicsWorld::Attach(world)`): 256 bodies, 1,024 pairs and
512 contacts, ten times its busiest body count and floors for the rest, saving about 0.57 MB a frame
world, 39 MB over the stargates world's 68.

**Exit criterion:** capacities measured over real traffic, set with a stated headroom, and
configurable by the game. **Met** 2026-12-22: the `physics` suite passes in `clang-debug`.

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
([J72](../runtime-and-platform/p2-ft-j72-the-cpu-frame.md)). The capacities are
`maxBodies`
8192, `maxBodyPairs` 32768 and `maxContactConstraints` 16384 (`PhysicsWorld.h`).

**Feature doc:** [physics](../../../physics.md).
