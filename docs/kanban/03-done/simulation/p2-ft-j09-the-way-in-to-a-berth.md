---
title: 'The way in to a berth'
description: 'A corridor down the berth''s normal'
date: '2026-11-26'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references: null
---

The way in to a berth, J09: a corridor down the berth's normal flown without stopping, and a
reservation kept while its vehicle comes nearer (neutral SDK)

<!--more-->

## As provisioned for Manifest

The way in to a berth, done properly, the roadmap's J09: every NPC and autopilot in Manifest docks
through it. No Manifest task consumes it beyond that yet:

**Manifest task (stage):** Manifest's travel, every docking (W10's zero-client run found the
circling)

**Exit criterion:** Every vehicle stopped out along the berth's normal before it came in, the
stopgap that cured one arriving fast and sideways overshooting and circling, and a reservation
lapsed after a fixed 300 s. **Done** 2026-11-26, to the user's design of 2026-11-21: one destination
flown as a corridor (`Ai::Destination::corridor`), round the sphere to the corridor's mouth, past
the point above by the platform's radius, at a speed that falls with the way left and each waypoint
no faster than its turn allows, then down the line onto the berth (`Ai::ArriveAlong`: along it as
Arrive, across it drawn back, no faster along than it comes back onto it), kept clear by shape and
in the berth's axes; a reservation put off each time its vehicle comes 1 m nearer (`kProgress`),
lapsing after the layout's `reservationSeconds`, now 60 by default, of no progress. The dock suite's
pin moved for the new flight; the steering suite's for the saved field alone
([docks](../../../docks.md#the-way-in)).

**Met:** from all round Highport, 2 and 4 km out, still or at 150 m/s across, all 48 land touching
nothing, each 12 to 26 s sooner than the stopgap, 2,818 s against 3,945 in all (`Docks benchmark`,
Release); the 24 at 2 km land within 80 s, where the stopgap took up to 92; from 10 km Highport's
shuttle is in its corridor in 87 s and clamped 30 s later, against 117 and 24; two side by side land
on the next pads, each down its own corridor, touching nothing; and a skiff flown in for far longer
than a two-second reservation keeps it, coming nearer, and lands.
