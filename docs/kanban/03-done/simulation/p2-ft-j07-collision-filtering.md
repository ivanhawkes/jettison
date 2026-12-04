---
title: 'Collision filtering'
description: 'A game''s layers and groups'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

Collision filtering, J07's row: a game's layers (`Physics::LayerDefinition`, the registry type
`Physics.Layer`, defined all at once by `PhysicsWorld::DefineLayers`) say what meets what, two
meeting when either names the other, and a body in no layer meets every body; a body's `layer` and
`group` are optional fields of its `Body`, so a world naming none saves the same bytes and no hash
moved, and bodies of one group never meet (Jolt's `GroupFilterTable`); `CastOptions::layer` casts
rays, sweeps and overlaps as a layer. The physics suite covers layered contacts, casts and overlaps,
groups, the definition errors, layers from files with a mod's meeting the base game's, and saves
([physics](../../../physics.md#layers-and-groups), [decisions](../../../decisions.md#physics))

<!--more-->
