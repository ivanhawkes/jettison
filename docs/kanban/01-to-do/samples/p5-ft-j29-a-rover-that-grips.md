---
title: 'A rover that grips'
description: 'The ground sample''s rover as a vehicle'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

The ground sample's rover as a vehicle that grips, not a box sliding on friction.

<!--more-->

## What remains

- The rover is a box sliding on the ground's friction, which needed 8 rad/s² to turn and drifts
  sideways, not a vehicle that grips (`source/samples/ground/src/Ground.cpp`).

Nothing stands on it.

**Feature doc:** [samples](../../../sample-game.md#the-ground-sample).
