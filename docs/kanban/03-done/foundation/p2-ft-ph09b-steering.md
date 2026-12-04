---
title: 'Steering'
description: 'Phase 9b'
date: '2026-11-12'
author: Ivan Hawkes
params:
    completionDate: '2026-11-12'
    due: null
    dependencies: null
    references:
        - p2-ep-ph09-ai-and-docks
---

Phase 9b, steering.

<!--more-->

## Work

Done 2026-11-12. Behaviours (`ai/Steering.h`) that are velocities, which flight assist holds: `Seek`
at full speed, `Arrive` at the speed it can still stop from (√(2ad), the last metres at the distance
a second), `Avoid` turning a ship aside from the first obstacle it would pass within its clearance
of, at the speed that makes up the shortfall in time, and never closing on any faster than it can
stop before the clearance, and `Separate` pushing apart ships nearer than their separation. The
simulation's steering (`Ai::Steering`, the system `steering`, after `spatial` and before `flight`):
an `Ai::Destination` (a point in the ship's frame, or an offset from an entity in its axes, with a
course's waypoints), an `Ai::Steered` (lookahead, clearance, separation), commands to set and clear
one, and events as a ship arrives and as a destination is lost; obstacles are every body but a
sensor within reach in the ship's frame, each the sphere of its shape (`PhysicsWorld::ShapeRadius`),
and its controls the velocity in its axes and a turn of its nose towards it. The spatial index kept
from the simulation (`spatial/SystemIndices.h`, the system `spatial`): an octree a system, from the
components each step, not state; `spatial` depends on `sim`. The scheduler's `before`, so a module
orders itself ahead of another's system. In the shell, the console's `traffic` sends up to sixteen
shuttles to places on a ring about the station, and the smoke run sends four.

## Exit criterion

Met: in the AI suite, arrive stopping a point mass from 2 km without passing the target by a
centimetre, avoidance's turn, its braking before and within a clearance and two ships head on
turning their own ways, a point mass flown at a station's centre going round it 10 m clear and on;
through physics, a ship arriving at rest by Ostra Highport facing its way, one whose way is through
the station flying round it more than 100 m from its centre, a course's waypoints passed in order, a
destination by the station turned with it and lost with it; twelve ships from 1 to 2 km all round
the station to places on a ring 250 m about it, their ways crossing at it, all arriving in 34.5 s
with no contact begun, their hulls 31.8 m apart at the nearest and 25 m from the station's sphere;
the same flight from the same start, and from a save part-way, to the same state hash, pinned in
Debug and checked in Release and under the sanitisers, whose gate now runs the `spatial` and `ai`
suites too.
