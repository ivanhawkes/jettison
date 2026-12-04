---
title: 'Layers in the picker and steering'
description: 'One rule for which layers meet'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

Layers in the picker and steering, J07's row.

<!--more-->

`Physics::LayersMeet` the one rule, `PickOptions::layer` picking as a layer from the layers'
definitions alone (`PhysicsWorld::Layers`, or `SnapshotPicker::DefineLayers` on a client with no
world), and steering's neighbour test skipping what its vehicle's layer would not meet and its own
group, its `byShape` sweep cast as the vehicle's layer; with no layers defined nothing moved. The
physics suite picks as a layer what `CastRay` as it finds; the ai suite flies a ship through a
station of a layer it does not meet and of its own group, and round one it does
([physics](../../../physics.md#layers-and-groups), [AI](../../../ai.md))
