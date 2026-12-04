---
title: 'The character controller'
description: 'A body of a fourth kind, for characters'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

The character controller, J56, placed by the user the same day: a body of a fourth kind,
`BodyKind::Character`, walked over Jolt's `CharacterVirtual` each step before Jolt steps the rest,
its kinematic body put where it walks to; `Physics::Character` (steepest slope, highest step, push),
`CharacterControls` (the velocity asked, relative to the ground, in the character's axes) set by
`SetCharacterControls` and refused with `CharacterControlsRefused` (`reason.physics.not_controller`,
`not_a_velocity`, in the four string tables), and `CharacterState` (ground state, entity, normal and
velocity, and the locomotion velocity, its motion over the ground in its own axes, shown in
snapshots). On the ground it takes the ground's velocity (`GetGroundVelocity`) and turns with what
it stands on, a local frame not turning; steps and slopes by `ExtendedUpdate`. Jolt's character
keeps no state between steps, so a load needs nothing but the body's record and the components; in a
world with a character a kinematic body moves from exactly where it was put. A world has characters
only once it calls `PhysicsWorld::AttachCharacters`, so a world without them saves the bytes it did
and no pinned hash moved; physics' layout stays 6. Loads and steps refuse what a character cannot
walk by. Exit criterion as met: the physics suite walks a capsule up four 25 cm steps onto a landing
and up a 25 degree ramp, and holds one at the foot of a 60 degree ramp with no locomotion; carries
one standing still on a deck crossing its frame at 3 m/s and turning at 0.5 rad/s, 17 µm and 4.4
µrad from where it settled after 3.5 s, its locomotion zero every step, the same to the bit in two
runs, while another walks it at the 1 m/s it asked; and a world saved mid-walk on the steps and the
deck and loaded steps on to the same state hash as the one saved
([physics](../../../physics.md#characters), [decisions](../../../decisions.md#physics))

<!--more-->
