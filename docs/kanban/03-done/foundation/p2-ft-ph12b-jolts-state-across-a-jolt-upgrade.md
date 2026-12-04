---
title: 'Jolt''s state across a Jolt upgrade'
description: 'Phase 12b'
date: '2026-11-13'
author: Ivan Hawkes
params:
    completionDate: '2026-11-13'
    due: null
    dependencies: null
    references:
        - p2-ep-ph12-saves-and-the-steps-interface
---

Phase 12b, Jolt's state across a jolt upgrade.

<!--more-->

## Work

Done 2026-11-13. Catalogue entry 25 ([decided](../../../decisions.md): physics keeps Jolt's state).
Physics' layout 4: after the layout, Jolt's version (`Physics::JoltVersion`, `BuiltJoltVersion`:
5.6.0) and those of its feature bits that change what it saves or how it steps (double precision,
the cross-platform determinism, 32-bit object layers), not the assertions or the profiler, which
differ between Debug and Release and change neither; and with each body's record, whether it sleeps.
A save of another version is loaded by rebuilding its bodies from the records, each where it was
placed, moving as it was and asleep if it was, Jolt's state passed over and the rebuild logged;
saved again, it is this build's. Layout 3 is read as 5.6.0's, which every save of it was.
`PhysicsWorld::SaveAsJoltVersion` writes a save as another version's, for the tests, and `Asleep`
says whether a body sleeps. The six pinned hashes with physics in them moved with the layout, each
checked to be its old value when layout 3 is written ([physics](../../../physics.md),
[persistence](../../../persistence.md)).

## Exit criterion

Met: in the physics suite, `replay-layout3.save`, written by commit `8177358`, loads with Jolt's
state and steps on to the bytes the run not saved reaches. A save marked as Jolt 5.5.0 loads by the
rebuild and steps on, and what it loses is measured: the bay of thrown cargo, rebuilt at step 180
with three pairs touching, keeps what touches, begins and ends the same pairs in every step, and is
2 nm out after a step and 57 µm by step 300; saved again, it carries on exactly. A crate asleep
against a block and in a sensor sleeps on where it lay, nothing beginning or ending, and a crate in
flight goes where it would have to the bit. The warm start: four crates thrusting in a row into a
block give 1.2 mm in the first step and 7.1 mm by the tenth, and rest 4.6 mm from where they would
have. In the dock suite, the clamps: a shuttle rebuilt on its way down onto its pad docks at the
same step in the same place, and rebuilt docked it is where it would have been ten seconds on, and
undocks touching only its pad.
