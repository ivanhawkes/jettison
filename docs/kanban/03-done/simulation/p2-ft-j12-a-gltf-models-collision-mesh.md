---
title: 'A glTF model''s collision mesh'
description: 'Collision shapes baked from a model'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

A glTF model's collision mesh, J12's row: a model's collision shape baked into a collision file
(`physics/CollisionFile.h`), a compound of convex hulls and meshes written by the binary archive as
a `Physics.Shape` of version 1, the same shape the same bytes, under the new world directory
`collision/` (`Host::kWorldDirectories`), so a server's pack and the world's digest hold it and no
model; `ReadCollisionFile` reads one through the VFS, and `ConvexHullPoints` simplifies points with
Jolt's convex hull builder. `jettison_bake_collision` (`source/tools/collision`) bakes one through
`Bake::CollisionShape`, the library the cook is to call: `collision-<name>` nodes are convex hulls,
`collision-mesh-<name>` meshes, and a model with neither a convex hull of each mesh node of at most
32 points. A dock vehicle names one (`VehicleDefinition::collision`, optional, so every file reads
as before) and collides as it, a mesh refused. The physics suite drops crates on a file's pods and
the keel between them where the box would hold them; the baker's suite bakes a model with
`collision-` nodes and one without, the same bytes twice; `bake_collision_cli` runs the tool; the
dock suite defines a vehicle from one. No pin moved
([physics](../../../physics.md#a-models-collision-shape),
[decisions](../../../decisions.md#physics))

<!--more-->
