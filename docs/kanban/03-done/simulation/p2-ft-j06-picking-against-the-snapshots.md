---
title: 'Picking against the snapshots'
description: 'A click answered at once, paused or not'
date: '2026-11-26'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references: null
---

Picking against the snapshots, J06: a click answered at once, paused or not, a hover outline every
frame, and static bodies left out where a game asks (neutral SDK)

<!--more-->

## As provisioned for Manifest

Picking against the snapshots, the roadmap's J06: what a player's cursor is over, and a click on a
paused world, without a command a frame. No Manifest task consumes it yet:

**Manifest task (stage):** None yet; Manifest's graphical client (L15) is the first

**Exit criterion:** A pick was a command the next step answered, so a paused world answered only
when it resumed, and a hover would have sent a command every frame. **Done** 2026-11-26:
`Physics::SnapshotPicker` casts a ray against the bodies as the two newest snapshots draw them, at
the alpha shown, with Jolt's own ray test on shapes built from their definitions
(`PhysicsWorld::FindShapeDefinition`, or its own for a client with no world), reading no simulation
state; `PickOptions` leaves out the camera's body, sensors and, asked, static bodies, which a game's
`PickSpace::statics` sets for the shell; the shell shows `Physics::Body` in its snapshots, answers a
click at once, paused or not, and outlines what the cursor is over each frame, but not with
`--frame-step`. The command `Physics::Pick` stays for a pick a game's rule acts on. No saved format
changed ([physics](../../../physics.md#casts-and-picking)).

**Met:** the `physics` suite's pick meets the upper crate of a stack as the world's `CastRay` does,
to its distance, finds the crate between two snapshots where `Sim::Interpolate` draws it, meets the
floor beside the stack and nothing there with `statics` off, passes through the body it ignores,
finds nothing for a ray of no direction or another frame, and passes over a body whose shape a
picker of its own was not given; the smoke test's pick, in the ground sample, is answered at once.
