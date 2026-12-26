---
title: 'Joints between bodies'
description: 'Hinges, sliders, springs and motors'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Two bodies held together: a hinge, a slider, a spring, a rope's length, and a motor to drive them.

<!--more-->

## What exists

Bodies touch and are swept and cast against ([physics](../../../physics.md)), and nothing ties one to another. Jolt
has every joint wanted here: fixed, point, distance, hinge, slider, cone, swing-twist and six degrees of freedom, with
springs and motors.

## What remains

- **A joint** is an entity's component naming two bodies, or a body and the world, by where it holds each. Its kinds
  come as they are asked for: fixed, hinge, slider and distance first; swing-twist with ragdolls
  ([J141](../process/p3-dl-j141-what-scope-leaves-out-revisited.md)).
- **Limits, a spring and a motor**, the motor's aim given by a command, so a door or a crane is worked as anything
  else is.
- **Breaking** at a load, told as an event.
- **State:** what Jolt carries over from step to step for a joint is part of the world, so it is saved, hashed and
  rewound with the bodies.
- **Both ends in one [frame](../../../glossary.md#frame-coordinates)**: a body that leaves for another frame breaks
  its joints or takes its fellows along. To settle.

**Done when** the ground sample has a swinging gate and a trailer behind the rover; a world saved mid-swing goes on as
the one that was not; two builds agree to the bit; and a hundred joints are measured.
