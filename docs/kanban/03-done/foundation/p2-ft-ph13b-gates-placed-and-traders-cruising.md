---
title: 'Gates placed and traders cruising'
description: 'Phase 13b'
date: '2026-11-14'
author: Ivan Hawkes
params:
    completionDate: '2026-11-14'
    due: null
    dependencies: null
    references:
        - p2-ep-ph13-crossing-a-system-gates-and-the-fleet
---

Phase 13b, gates in manifest's places, and the traders cruising.

<!--more-->

## Work

Done 2026-11-14. Catalogue entry 26 (9a, 9f). The gates are in Manifest's places: Halcyon Gate a
moon gate about Ostra, Vesper Gate one about Corva, Vesper Deep Gate and Marrow Gate star gates
about their suns, each on its parent's orbit and facing a planet (`JumpPointFacing`), so a ship
comes out in the gate's own frame and no longer beside a station. A second station in Halcyon, Ostra
Anchorage, a mining block in low orbit over another of Ostra's economic blocks (its layout and a
market, `defs/stations`, `defs/markets`), gives a run within a system to cruise between. A trader's
`cruise` task (`app/src/Traders.cpp`), with `gate` or `market` for its argument: flown out of a
station's 2 km reach round the station as `fly-to-gate` goes, then `Ai::Cruise` with its sender,
running until it arrives, and failing if refused; the tree is `leave`, then for each jump `cruise
gate`, `fly-to-gate`, `jump`, then `cruise market` and `dock`. A route's crossings are costed by the
ship's drive, the new `Ai::CrossingByCourse` overload taking a time of the course's length
(`CourseTime`), the trader giving its drive's seconds and 45 s to leave a station's reach and come
in to a gate, so the run's credits a second are weighed in the time it takes. Arrivals are spread:
the lanes' ring placement is now `Detail::ClearPlace`, shared, and a cruise's arrival, which
`CruiseTravel::Attach` now gives physics for the hulls' radii, comes out clear of every body there
and of what arrived before it in the step by `kArrivalClearance`.

## Exit criterion

Met: in the app suite the seven traders trade for two hours of the galaxy's time, 76 runs sold, 221
cruises of 17 to 73 s and none refused, 289 arrivals by lane and cruise, the tightest 35 m between
hulls against the 20 m asked, no contact but the traders' own on their pads, and the world saved at
four hours carries on to the hash the original reaches, pinned at `0x487ab0bd2d27a6b8` (moved from
`0x4b2e0ff03b7e40b4`, since the traders now cruise where they flew, and a third market changes what
they choose; no other suite's pin moved). In the ai suite two ships set out four metres apart arrive
at Pell 20.007 m between hulls; the gates are checked at each of their parents. The reference frames
are unchanged but the market screen's, whose other markets now name Ostra Anchorage.
