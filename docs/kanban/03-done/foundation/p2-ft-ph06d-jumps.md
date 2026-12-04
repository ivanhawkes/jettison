---
title: 'Jumps'
description: 'Phase 6d'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph06-star-systems-and-galaxy
---

Phase 6d, jumps.

<!--more-->

## Work

Done 2026-11-11. The jump-lane graph is `celestial/Galaxy.h`: the systems by name and file (and a
scene file where one is authored), the lanes between a jump point in each of two systems, travelled
both ways, with a transit time, a jump point the end of one lane (see
[decided](../../../decisions.md)), each system's file checked against the lanes that end in it, and
a system's exits in the galaxy's order; `systems/galaxy.yaml` joins Halcyon to two new systems,
Vesper and Marrow, in a line. The simulation is the galaxy's: `Sim::InSystem` says which system's
frame an entity's `Transform` is in (the system's name hashed, `kNoSystem` on a lane), snapshots
carry it, no interpolation crosses a jump, and a system scene's traffic layer shows its own system's
entities alone. `JumpTransition` (`scene/JumpTransition.h`) jumps behind a fade in the output pass,
under the UI: the destination's files read on the I/O worker as the fade rises and parsed on the
main thread (see [decided](../../../decisions.md)), a destination that fails abandoned with the fade
lifting on the system left, the scene replaced once the fade covers the frame, and the fade held
until nothing is loading for the first time (`ResourceManager::Loading`) or for 8 s. `SceneFile` is
a scene file read and checked before it replaces anything. The shell reads the galaxy (`--galaxy`),
jumps with J, the console's `jump` and the Scene panel, and frames the jump point it arrives at; the
smoke sequence gains a jump stage.

## Exit criterion

Met: the scene suite runs a galaxy's simulation with ships in Halcyon, in Vesper and on the lane
between them, one step every frame, and jumps presentation from Halcyon to Vesper and back. Vesper's
bodies and traffic replace Halcyon's, among them the courier that came out of the lane while the
jump was under way, at the gate, and Halcyon's ships are where every step put them. The smoke test
jumps once in each scene, under validation and synchronization validation, the simulation running 94
to 105 steps through each jump: 1.6 to 1.8 s on lavapipe, 0.2 to 0.4 s of it streaming the new
system in.
