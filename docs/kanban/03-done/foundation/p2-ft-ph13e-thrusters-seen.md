---
title: 'Thrusters seen'
description: 'Phase 13e'
date: '2026-11-14'
author: Ivan Hawkes
params:
    completionDate: '2026-11-14'
    due: null
    dependencies: null
    references:
        - p2-ep-ph13-crossing-a-system-gates-and-the-fleet
---

Phase 13e, thrusters seen.

<!--more-->

## Work

Done 2026-11-14, before 13d, at the user's asking: a ship flown by its AI shows when it fires its
engines and its manoeuvring jets. The flight model writes each ship's `Physics::Thrust` every step
(`physics/Flight.h`), the share of each axis's thrust, along and about it, that changed its
velocity: shown in snapshots, and neither registered, saved nor hashed, since nothing in the
simulation reads it, so no pin moved; the snapshots no longer carry `FlightControls`. Each ship
proxy of the simulation's (`app/src/Dressing.h`) has a port at each engine nozzle and a jet at each
of fourteen manoeuvring ports, a cluster each side of the bow and the stern firing out, up and down,
and the bow's forward; `ShowThrust` fires each from the snapshot's thrust, an engine by the thrust
ahead and a jet by how far its push and its turn about the hull's middle lie along the thrust and
turn fired, its emitter's plume or puff as dense as it fires, at rest in the station's frame. Each
nozzle glows at 3% at rest and warms towards how hard it fires with a time constant of a second,
cooling over two and a half.

## Exit criterion

Met: in the physics suite a ship at full ahead fires all of its forward thrust, shown in its
snapshot; held at 150 m/s it fires nothing; let go it brakes astern at full and turns at full about
the axis asked; one no longer flown has no thrust. In the app suite a shuttle's proxy has two
engines and fourteen jets; firing nothing shows nothing; half ahead a plume half as dense as full;
astern the two bow jets; a strafe two jets, a climb four, a yaw three; a ship with no thrust
nothing; its nozzle at 3% warms to 64.2% of full in a second of firing and cools by e in two and a
half. Under Xvfb the shuttle lifted off its pad by the docks fires its four downward jets, their
nozzles warm, and holding 20 m/s it fires nothing as they cool. The reference frames `docked` and
`dock-sequence` are updated for the nozzles at rest.
