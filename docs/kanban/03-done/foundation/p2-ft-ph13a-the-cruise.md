---
title: 'The cruise'
description: 'Phase 13a'
date: '2026-11-14'
author: Ivan Hawkes
params:
    completionDate: '2026-11-14'
    due: null
    dependencies: null
    references:
        - p2-ep-ph13-crossing-a-system-gates-and-the-fleet
---

Phase 13a, the cruise.

<!--more-->

## Work

Done 2026-11-14. Catalogue entries 22 and 26 ([decided](../../../decisions.md): a ship crosses a
system by cruising). `Ai::Cruise`, with its sender, takes a ship to a body of its system
(`ai/Cruise.h`): out of physics and its frame, its body kept in its `Ai::Cruising`, placed each step
along its course by the system `cruise`, after the lanes'; and out at rest, facing the body, a
quarter of its radius and 4 km beyond it and no nearer than where its gravity pulls at 1 m/s², which
a ship's assist holds against, in its frame or, for a gate by a station, the station's, so a frame
changes at a cruise's ends and a lane's and nowhere else. Its time is the hull's drive
(`Ai::CruiseDrive`, a hull definition's `cruise`), the seconds for 10⁸ m rising as the distance's
fourth root; the target's place at arrival and the time are solved from each other in eight rounds;
the course is straight legs round the stars, planets and moons in the way (`Ai::Waypoints`, 2 km
clear), relative to its carrier, the nearest body both ends orbit, and carried with it, each body in
the way placed where the ship passes it; along it the ship eases out and in by an in-out cubic and
faces along its leg. Refused with a reason (`reason.ai.*`, in English and German) for a ship its
sender does not command, cruising already, of no drive or on rails, within 2 km of a station's
radius, already where it would arrive, to a body its system does not have, or of no course; a lane
is refused to a cruising ship. The shell gives every ship its hull's drive, sends the player's with
`cruise <body>`, and its flight panel, controls and pilot camera follow the ship's frame from the
snapshots ([cruising](../../../../../manifest/docs/space.md#cruising)).

## Exit criterion

Met: in the ai suite, the shuttle's drive takes Highport to Pell, 392,995 km, in 56.3 s, the whole
steps its course's length gives; out of physics and its frame and in its system throughout, clear of
Ostra and Pell at every step, 15 km out a second in; out in the step its arrival names at 2,214.7 km
from Pell's centre, where Pell pulls at 1 m/s², to a part in 10⁹, facing it, at rest in Pell's
frame, with its body made in the next step; and back to Halcyon Gate, in Highport's frame, to the
millimetre. A course from the far side of Ostra goes round it by four points, 389 km above it at
nearest; a ship arriving off Ostra, 19,965 km from its centre, is held by its assist to within a
metre for a minute; to the star takes 243 s, carried by it; each refusal gives its reason, and a
world saved mid-cruise arrives at the hash the one saved does. In the shell under Xvfb, the ship out
of the lane at Vesper Gate cruises to Corva, 52,522 km in 34.1 s at up to 3,218 km/s, the flight
panel counting down, and arrives facing it 87,504 km from its centre; within Highport's reach it is
refused, worded from the table.
