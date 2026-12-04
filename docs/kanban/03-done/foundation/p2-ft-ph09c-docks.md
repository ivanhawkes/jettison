---
title: 'Docks'
description: 'Phase 9c'
date: '2026-11-12'
author: Ivan Hawkes
params:
    completionDate: '2026-11-12'
    due: null
    dependencies: null
    references:
        - p2-ep-ph09-ai-and-docks
---

Phase 9c, docks.

<!--more-->

## Work

Done 2026-11-12. Catalogue entry 31. The module `dock`, a simulation module above `ai` and
`physics`. Definitions (`dock/Definitions.h`): a hull (`defs/hulls`) with its length, beam and
height, within its pad class's largest hull, its class and its cargo hatch, colliding as its box; a
station layout (`defs/stations`), named by a station in its system's file
(`Celestial::Body::layout`), with its decks and piers as boxes, which the station collides as
(`DeckShape`), its pads (class, place, normal, heading, and for display or not) and its cargo bays,
checked as it is defined: every pad all on a deck or a pier, none overlapping, nothing of the
station over any out to its sphere. The simulation's (`dock/Docks.h`): `MakeStation` builds a
station's kinematic body on its rails and an entity for each pad on the same rails, free, reserved
until a step, or holding a ship; `RequestPad` and `ReleasePad`, in command order, give the smallest
free pad a hull fits, the lowest numbered first, or a place in a first come, first served queue
served from the front as pads come free; a reservation lapses after the layout's seconds; one claim
a ship; a pad clamps only its own ship; each command carries its sender (`Sim::Controller`) and is
refused from one that does not control the ship (`Sim::ControlledBy`); `Park` puts a ship on a pad
as a game starts one. The approach: a course round the station's sphere to the point above the pad,
then down its normal kept clear by the hull (steering's `Destination::byHull`, the ship's shape cast
along its way) and turned to the pad's heading (`Destination::facing`), clamped within reach as a
kinematic body on the station's rails ([decided](../../../decisions.md)); undocking lifts it back to
the point above, where it gives the pad up. `PhysicsWorld::RailsPlace`. In the shell,
`app/src/Docking.h` is gone: every station naming a layout is built at the start with three ships
parked on it, the ship starts docked on Highport's pad 1 and trades there, the console's `undock`
lifts it and `dock [manual]` asks for a pad; the layouts are drawn plainly (`app/src/Stations.h`),
and the system scene no longer draws a laid-out station as its box. Ostra Highport is 1.5 km across,
twelve L pads on four piers, and Corva Refinery 600 m, four M and two S; the stations' radii in
their system files are their layouts' spheres, 763 and 303 m, and the gates are where they were. The
shell's save section is version 2, without the port, and saves from before 9c are refused
([decided](../../../decisions.md)).

## Exit criterion

Met: in the dock suite, two shuttles asking in one step given pads 2 and 1 in command order, the
other way round when asked the other way, and the same every run; a hull that fits only an L pad
given the L and a second queued while both M pads stay free; a queue of three served in order as
pads come free, a shuttle given an S pad past a hull waiting for an M; a reservation lapsing at its
120th step, two seconds, and its pad given to the shuttle waiting behind; a display pad never given,
and refused to `Park`; a shuttle from 10 km on Highport's far side over its pad in 111 s and clamped
24 s later, with no contact on the way, and lifted clear by undocking with the one contact of its
hull on its own pad as it is let go; and the approach saved on the way down and replayed to the same
state hash, pinned in Debug at `0x51f97f0abd04afc2` and checked in Release and under the sanitisers,
whose gate now runs the dock suite too. Steering's flight is unchanged, still 9b's hash with the new
fields unsaved, and is re-pinned at `0x2408699817714f70` with them.
