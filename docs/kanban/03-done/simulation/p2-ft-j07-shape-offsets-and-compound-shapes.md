---
title: 'Shape offsets and compound shapes'
description: 'Two of J07''s rows'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

A shape's offset and compound shapes, two of J07's rows: every `ShapeDefinition` has an `offset` and
a `turn` placing it in its body, and the kind `Compound` lists its `parts`, definitions of their own
each with its offset and turn, built as Jolt's `StaticCompoundShape` and read from shape files as
every shape is; a cast's hit names the part it met (`CastHit::part`), in `PhysicsWorld` and
`SnapshotPicker`, while contacts and overlaps name bodies
([decisions](../../../decisions.md#physics)). The physics suite places a shape by offset and turn,
casts, sweeps and overlaps a compound, meets a dynamic one with a wall, refuses an empty or broken
one and a mesh part, and round-trips a shape file; no hash pin moved
([physics](../../../physics.md))

<!--more-->
