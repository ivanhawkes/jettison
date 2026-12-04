---
title: 'A gate flown through'
description: 'Phase 13c'
date: '2026-11-14'
author: Ivan Hawkes
params:
    completionDate: '2026-11-14'
    due: null
    dependencies: null
    references:
        - p2-ep-ph13-crossing-a-system-gates-and-the-fleet
---

Phase 13c, a gate flown through.

<!--more-->

## Work

Done 2026-11-14. Catalogue entry 26 ([decided](../../../decisions.md): a gate sends the ships it has
cleared). Each jump point's gate is an entity (`ai/Gates.h`, `Ai::Gate`), made at the start
(`Gates::MakeGates`, the shell's `OpenGates`, which also gives a world saved before gates its own)
and saved: a kinematic sensor on the jump point's rails and in its frame, a cylinder of the ring's
radius 60 m deep (`Gates::RingShape`), turned as the jump point faces (`Celestial::BodyOrientation`,
which physics' rails now use). `Ai::RequestTransit`, with its sender, clears a ship at once if the
gate is free or queues it, as a pad does, the ship holding an `Ai::Transit`; refused with a reason
(`reason.ai.*`, English and German) for a sender that does not command the ship, a ship not flying
or not in the gate's system and frame, one already cleared or waiting, a gate no lane leaves
through, a hull larger than the ring, and what the game's `Ai::TollRule` refuses. The system
`gates`, after the lanes', sends a cleared ship touching its ring along the lane, charging its owner
as it enters (`TransitSent`); lets every other body that begins to touch a ring pass through with a
reason, charged nothing (`GatePassed`); lapses a clearance unused for two minutes; gives up one
whose ship has gone, left the frame or cruises; and clears the next in the queue. Each lane has a
toll, carried by its exits and routes: since the same day, the light years between its systems at
the galaxy's rate (`tollPerLightYear`, 500 credits; Vesper 4 light years from Halcyon, Marrow 12
beyond), 2,000 credits the moon gates' hop and 6,000 the star gates'
([decided](../../../decisions.md)), where it was first a number of the lane's; the sample's rule
draws it on the owner's purse (`App::ChargeTolls`, `reason.shell.short_of_toll`). A ship comes out
of a lane ahead of the ring, clear of its sensor, and gives up its destination as it enters one;
arrivals keep clear of no sensor. A trader's tree is now `cruise gate`, `clear`, `fly-through`,
`jump`, its runs weighed net of their tolls and the tolls on to its market kept back from what it
buys. The shell's `transit [gate]` asks for its ship, the flight panel counts the clearance down,
and the scene jumps as the gate sends the ship; `jump`, J and the galaxy panel stay the tools' jump
([gates](../../../../../manifest/docs/space.md#gates)).

## Exit criterion

Met: in the ai suite a ship cleared at Halcyon Gate and flying at 100 m/s from 400 m out is sent as
it reaches the ring's near face, about 222 steps on, and charged the 2,000 credits, coming out at
Vesper ahead of that ring unseen by it; two ships flying through uncleared, one of them waiting in
the queue, pass through 600 m out the far side with `reason.ai.not_cleared`, in Halcyon on their
credits; a clearance lapses in the 7,200th step and the gate clears the next in its queue in that
step; a cleared ship whose owner has spent the toll passes through with the rule's reason and frees
the gate; each refusal gives its reason; and a world saved with a ship cleared and one waiting goes
on to the hash the original reaches. In the app suite the seven traders over two hours are sent
through gates 65 times for 130,000 credits, 7 waiting their turn, the longest 33.8 s from cleared to
sent, with none refused, lapsed or passing through unsent; 81 runs sold, the tightest arrival 34 m
between hulls; the pin moved to `0x5546eebbec058964` (from `0xb84ccd89f6ba5ea8`, since the traders
now wait at gates and pay tolls; no other suite's pin moved). In the shell under Xvfb, the shuttle
cruised to Vesper Gate was cleared by `transit`, the panel counting down; let lapse, then asked
again and queued behind a trader, cleared 7 s later, flown through at 144 m/s, sent and charged
2,000 credits, the scene jumping to Halcyon, and out at Halcyon Gate 40 s on with 248,000 credits.
