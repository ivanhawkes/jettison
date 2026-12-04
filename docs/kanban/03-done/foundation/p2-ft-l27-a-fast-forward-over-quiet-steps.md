---
title: 'A fast-forward over quiet steps'
description: 'Quiet cruising steps passed in one'
date: '2026-11-20'
author: Ivan Hawkes
params:
    completionDate: '2026-11-20'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

A fast-forward over quiet steps, for Manifest's L27 (4).

<!--more-->

The fast-forward over quiet steps, provisioned for Manifest's L27 (the user's, 2026-11-20, after
L26).

**Exit criterion:** A cruising step of Manifest's is 13 µs, nearly all of it the engine's movement,
so a 4.49-day cruise is 23 million steps a formula could place. **Done** 2026-11-20
([architecture](../../../simulation.md#quiet-steps-and-fast-forward),
[decided](../../../decisions.md)): `Sim::Quiet`, given with `SimWorld::RegisterSystem`, and
`SimWorld::FastForward`; quiets for physics, flight, cruise, lanes, gates, docks, steering, the
spatial index and behaviour trees (`Ai::TaskWake`), and the sample's markets, damage and traders'
cruise. A kinematic body in a world with nothing dynamic is put where it is, asleep, its `Velocity`
what the move implies. A spike first measured both worlds settling: Manifest's stations and the
sample's, docked ships and all, asleep and Jolt's state the same bytes each step within 60 steps; a
body's place far out, less its frame's, moving 2 to 14 times a day by up to 30 nm, which woke it;
and a gate's ring, a sensor, turning every step. Manifest's own: `Breathe` draws every crewed ship's
life support each step and `Observe` reports every docked fleet's venues each step, so its quiets
are its work.

**Met:** the sim suite passes over a world's quiet steps to the bytes stepping gives at every stop,
runs one step for a queued command and every step for a system with none; the physics suite passes
over a lift's plate and a turning carousel's sensor for 19,997 steps in one call, the sensor still
turning by its velocity, then senses a body dropped through it, the two worlds the same 240 steps
on; the space suite cruises Highport to Pell past a ship parked on rails, and crosses a lane, each
the same at every stop; the sample's stations, parked ships and all, an hour in a few calls; a
behaviour tree's waits and a task's wake, ten rounds in 54 calls. Three pinned hashes moved, the
dock's approach and deck and the sample's traders: half an hour of the traders' galaxy (every
trader's place, runs and cargo, every market's stock and prices) is the same to the bit before and
after. Manifest's `company` and `fixture` pins move with it; its step budget is unchanged (13.4 µs).
