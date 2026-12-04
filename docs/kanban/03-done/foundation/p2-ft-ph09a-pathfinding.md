---
title: 'Pathfinding'
description: 'Phase 9a'
date: '2026-11-12'
author: Ivan Hawkes
params:
    completionDate: '2026-11-12'
    due: null
    dependencies: null
    references:
        - p2-ep-ph09-ai-and-docks
---

Phase 9a, pathfinding.

<!--more-->

## Work

Done 2026-11-12. A* (`ai/Pathfinding.h`): a consistent estimate or none, the open nodes expanded by
estimate and then index, a way in replaced only by a cheaper one, so of equal routes the same one
every run; a graph, a cost or an estimate that is not one refused. Routes across the galaxy
(`ai/Routes.h`, `PlotRoute`) over its jump points: a lane joins its ends at its transit time, and a
system's jump points each other at a crossing cost the caller gives, so two jumps are weighed
against one and a long crossing. Courses across a system (`Waypoints`, `PlotCourse`): a ring of six
waypoints about each star, planet and moon, legs joined where they clear every body by a clearance,
an end near a body given its own way out, searched with the straight-line distance;
`CrossingByCourse` makes a route's crossings from them. The simulation's jump (`ai/Lanes.h`,
`LaneTravel`): `EnterLane` sends an entity along the lane through a jump point of its system, in
none for the transit in whole steps, and the system `lanes`, after physics, brings it out at the far
gate at rest, facing the way the gate faces (`Celestial::JumpPointFacing`: its planet, with its
station before it), in the frame of the station the gate keeps by; events at both ends and a refusal
saying why. `ai` depends on `celestial` and `physics`. The sample gates moved beside their stations
(5 and 6 km, beyond each station from its planet, orbiting it with its period), and their rings face
the way a ship leaves them. In the shell, a jump along a lane takes the ship (flown again as it
comes out), binds it to the arrival system's station, and the console's `route` plots the way from
the ship to a system.

## Exit criterion

Met: in the AI suite, A* against a graph's known answer, a grid's known detour with and without an
estimate, and against Floyd and Warshall over every pair of twenty random graphs, each path walked
and found the same twice; ties broken the same in either adjacency order; routes across the sample
galaxy end to end and back (105 s, two jumps), a shortcut weighed against a slow crossing, crossings
asked the same every run; courses round a planet at the known length over its ring and no shorter
than the sphere's own geodesic, kept off by a clearance, out from under a ring's face, from Ostra
Highport to Pell round Ostra across an orbit; a ship entering Halcyon Gate, out of physics for the
2,400 steps of its 40 s, out at Vesper Gate at rest in Corva Refinery's frame looking at it 5 km
off, and a world saved mid-transit, and a replay, arriving with the same state hash.
