---
title: 'Overlap queries and all-hit casts'
description: 'Every body in a shape or along a ray'
date: '2026-11-26'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references: null
---

Overlap queries and casts that return every hit, J07.

<!--more-->

`Overlap`, `OverlapSphere`, `CastRayAll` and `CastShapeAll` (neutral SDK)

## As provisioned for Manifest

Overlap queries and casts that return every hit, the roadmap's J07: "every body in this shape" and
"everything along this ray", for triggers and AI. No Manifest task consumes them yet:

**Manifest task (stage):** None yet; steering did without

**Exit criterion:** Physics found the first body along a ray or a swept shape and nothing else, so a
trigger's volume or everything along a line had no answer. **Done** 2026-11-26:
`PhysicsWorld::CastRayAll` and `CastShapeAll` return every body the cast meets within the distance
across every local frame, each once at its nearest hit, nearest first and a tie by entity, the first
what `CastRay` and `CastShape` return; `Overlap` returns the bodies a defined shape placed at a
transform overlaps and `OverlapSphere` those a sphere overlaps, each once in entity order.
`CastOptions` applies to all four, a mesh shape is refused as `CastShape` refuses it, and Jolt's
narrow phase does the work with all-hit collectors. `CastRay` and `CastShape` share their hit's
building with the new casts. No saved format changed
([physics](../../../physics.md#casts-and-picking)).

**Met:** the `physics` suite's ray down a stack returns the upper crate, the lower and the floor in
that order, the first equal to `CastRay`'s hit, leaves out the body it ignores and those past its
distance, and finds nothing upward or in another frame; a plate swept down the same way meets the
same three, the first as `CastShape`; a crate's volume placed across the join of two crates overlaps
both in entity order and not the floor, a sphere there the same and around nothing none; a shape not
defined, a direction of no length, a distance, radius or place that is not valid, and a position
that is not finite are refused; and a second world made the same way gives the same answers.
