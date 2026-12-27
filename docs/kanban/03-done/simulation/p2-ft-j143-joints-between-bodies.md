---
title: 'Joints between bodies'
description: 'Hinges, sliders, springs and motors'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references: null
---

Two bodies held together: a hinge, a slider, a spring, a rope's length, and a motor to drive them.

<!--more-->

A `Physics::Joint` is a component on an entity of its own naming two bodies, or a body and the world, by where it
holds each: fixed, hinge, slider and distance, with limits, springs, and a motor whose aim the `DriveJoint` command
gives. It breaks at a force or a torque and tells it with `JointBroken`. A world has them by
`PhysicsWorld::AttachJoints`; one without saves and hashes as before.

**Decided** ([decisions](../../../decisions.md#physics)):

- A joint breaks, with its reason, as its ends come to be in two frames or two local frames. It takes no fellows along.
- What Jolt carries from step to step is saved, hashed and rewound as the engine's own checked numbers.
- Joints are solved in the order of their entities, so a world loaded or rewound solves them as the unbroken one does.
- Joined bodies pass through each other unless the joint says they collide.
- A jointed body sleeps only once it has all but stopped: by Jolt's measure a gate on a soft spring was put to sleep
  14 degrees open, at the end of a swing.

**Met:**

- The [ground sample](../../../sample-game.md#the-gate-and-the-trailer) has a gate that swings shut behind the rover,
  and a trailer behind it at the console's `trailer on`.
- The `physics` suite saves and rewinds a machine of every kind of joint in mid-swing, and `sample-ground` saves the
  rover towing with the gate moving, 33 times: each goes on to the same bits.
- Debug and release builds give the machine the same pinned state hash.
- `joint_benchmark`, release, on a machine in use: a step of 100 bodies takes 0.05 ms free, 0.20 ms each on a joint and
  0.21 ms in one chain. To be timed again on a quiet one.

**Left:** contacts' impulses and the time a body has been still are not saved, for joined bodies as for any other, so a
world saved as they touch, or as they come to rest, goes on closely but not to the bit. The rest is in
[physics' limits](../../../physics.md#limits-and-open-work). Swing-twist joints come with ragdolls
([J141](../../01-to-do/process/p3-dl-j141-what-scope-leaves-out-revisited.md)).
