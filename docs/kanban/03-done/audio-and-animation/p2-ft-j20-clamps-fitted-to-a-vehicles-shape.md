---
title: 'Clamps fitted to a vehicle''s shape'
description: 'J20''s first row: where a berth''s clamps grip'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

A berth's clamps fitted to a vehicle's shape, J20's first row.

<!--more-->

`Docks::FindClampGrips` gives where a berth's four clamps meet a vehicle, in the berth's axes with
it resting there, found once as the vehicle is defined: two a side a quarter of its length fore and
aft, 0.34 of its height up (`kClampAlong`, `kClampGripHeight`, the retired sample's bite). A box
vehicle is gripped on its box's sides; one naming a collision file where a ray in across the berth
from the box's side first meets its shape (`PhysicsWorld::CastRayOnShape`, a ray on a defined shape
alone, which the snapshot picker now casts through too), within a quarter of the beam
(`kClampTravel`); a clamp with no side in that reach stays open
([decided](../../../decisions.md#docks)). No state: no save field, no pin moved. The dock suite
grips a vehicle of two pods and a keel on its pods' outer sides, half a metre in from its box's, its
port aft clamp left open with only the keel 2.5 m in, and parked on a berth each grip is where a ray
in from beside it meets the body; a box vehicle is gripped on its box's sides; the physics suite
casts on a collision file's shape alone. Reference views 0 pixels, smoke test unchanged
([docks](../../../docks.md#where-the-clamps-grip))
