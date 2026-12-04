---
title: 'Sensors, contacts and queries'
description: 'Phase 7c'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph07-physics-and-flight
---

Phase 7c, sensors, contacts and queries.

<!--more-->

## Work

Done 2026-11-11. A sensor is a `Physics::Body` marked `sensor`: it meets nothing, sees dynamic
bodies enter and leave it, never sleeps, so a ship come to rest in it is still seen (a static sensor
is kinematic to Jolt, which a static one would not do), and is placed rather than swept.
`Physics::OnRails` gains an offset and a turn, a place on its body, which is how a docking zone
rides before a station's dock. Contacts are the simulation's (see [decided](../../../decisions.md)):
`PhysicsWorld::Contacts` is what the last step began and ended, in order of pair, a beginning with
the point, the normal and the speed the two closed at, and `Touching` is what touches a body now,
both saved (the physics layout is 3), so a system before `physics` reads after a load what it read
before the save; a pair touches while Jolt's cache holds a contact between them, while one was added
this step, or while both sleep. `CastRay` and `CastShape` find the first body along a ray or a swept
convex shape across every frame of a system, sensors and the caster's own body left out unless asked
for, with the frames placed at a time of the caller's (`CastOptions::framesAt`). Picking is a
command answered by an event (see [decided](../../../decisions.md)): `Physics::Pick` is a ray
presentation drew from what it shows, cast at the time it showed, and `Physics::Picked` the answer;
`Render::ScreenRay` is the ray through a point of the window. The shell gives the station a docking
port, a sensor 40 m on a side before its dock, and docks a ship moving under 2 m/s in it
(`app/src/Docking.h`: `DockingPort`, `Docked`, the system `shell.docking` after `physics`, and
`ShipDocked` and `ShipUndocked` events); a left click picks, and the hit is marked and named. The
smoke sequence gains a pick stage.

## Exit criterion

Phase 7's exit criterion: met (row 7). The physics suite's exit run flies a ship at 60 m/s through
Highport's docking zone into its hub as the station goes round its orbit: the zone sees it enter and
pushes nothing; the hub's contact begins at 60.0 m/s on the hub's end, its normal from the station
towards the ship, and ends two steps on as the ship bounces; brought to rest by its assist where it
slid, the ship is still in the zone; and a pick drawn from 30 m behind it, half a step behind the
simulation as presentation shows it, finds it. The run is pinned to state hash `0x31230f3312efb2be`
in Debug, Release and under ASan and UBSan, carries on to the same bytes and the same contacts saved
mid-impact and loaded, and its five recorded commands, the pick among them, replay it. The suite
checks sensors static and kinematic, a body asleep against a block and in a zone, bodies removed and
made again, rays and shapes cast across frames, and a ray drawn at the time shown, which misses the
station without its frames placed then. The app suite docks a ship slowed in a port and undocks it
as it backs out or as the port goes; in the shell, driven headless with xdotool, a click picked
Highport at 143 m and the ship at 280 m, and the ship, flown into the port and let go, docked,
picked the dock from behind at 56 m, and undocked as it backed out. The bay's run in the 7a row is
re-pinned to `0x4895fc9865cd3dc6`, since a save now holds contacts and the new fields.
