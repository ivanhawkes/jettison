---
title: 'A vehicle''s own rigs'
description: 'Landing gear and hatches'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Rigs of a vehicle's own, such as landing gear and a hatch.

<!--more-->

## What remains

- Rigs of a vehicle's own (landing gear, a hatch), which the docks' vehicle proxies lack.

## What exists

Rigs and their clips from glTF (`source/engine/animation/include/jettison/animation/Rig.h`), and
where a berth's clamps grip a vehicle, on its box or its collision shape
(`Dock::Docks::FindClampGrips`, [docks](../../../docks.md#where-the-clamps-grip)).

**Feature doc:** [animation and cinematics](../../../animation.md).
