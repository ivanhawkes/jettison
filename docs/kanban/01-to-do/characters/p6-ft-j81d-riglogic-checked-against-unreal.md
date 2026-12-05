---
title: 'RigLogic checked against Unreal'
description: 'Joints and shapes against Unreal''s values'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ep-j81-riglogic-and-dna-in-the-engine
---

The engine's RigLogic checked against Unreal's values
([J81d](../../../characters.md#j81-riglogic-and-dna-in-the-engine)).

<!--more-->

## The export

**Unreal's values for J81d are exported** (2026-12-06): `betty.rig-evaluation.json` in the characters
project holds Betty's joints and animated maps' weights as Unreal 5.8 evaluates them at the six
settings of `scripts/metahuman-check.sh`'s clip. Her face mesh in Unreal has no morph targets, so no
shape weight is compared ([J81d](../../../characters.md#j81-riglogic-and-dna-in-the-engine)).
