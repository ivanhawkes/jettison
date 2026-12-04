---
title: 'Jolt in the simulation'
description: 'Phase 7a'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph07-physics-and-flight
---

Phase 7a, Jolt in the simulation.

<!--more-->

## Work

Done 2026-11-11. Jolt in double precision and `CROSS_PLATFORM_DETERMINISTIC`, out of the planned set
and linked privately by `physics`, with assertions in Debug trees through the engine's and its
profiler zones as Tracy's. `PhysicsWorld` is a service the simulation world owns
(`Sim::WorldService`, saved after the components and loaded in two halves; the world's save is
version 2): a body is an entity with a `Physics::Body`, a `Sim::Transform` and a `Sim::InSystem`,
static, kinematic (moved to its `Transform`, as a station on its orbit) or dynamic (its `Transform`
and `Physics::Velocity` written back, and what the game writes over them taken); shapes are
definitions by name (box, sphere, capsule, cylinder, convex hull, mesh), built when defined; a Jolt
world per star system with bodies, stepped in the fixed step on one thread; body identifiers chosen
by the engine, so a loaded world makes the same ones; a save holds the bodies' records and Jolt's
state, contacts included.

## Exit criterion

Met: the physics suite's recorded run, a closed bay in Halcyon with a turning paddle and cargo of
every shape thrown about it, two crates meeting in Vesper, and every way a body changes, keeps every
body in the bay and is pinned to state hash `0x5b883fdf0f57a951` in Debug, Release and under ASan
and UBSan; saved part-way and loaded, it steps on to the same bytes, and its recorded commands
replay it. The gate now runs the Release suites, and with `--asan` the `sim` and `physics` suites,
against those values.
