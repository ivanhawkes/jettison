---
title: 'Out of a station''s reach'
description: 'A cruise refused within a station''s reach'
date: '2026-11-20'
author: Ivan Hawkes
params:
    completionDate: '2026-11-20'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Out of a station's reach, for Manifest's W05 (4).

<!--more-->

The flight out of a station's reach, provisioned in Manifest's W05 (2026-11-20), where its travel
leaves a pad for a cruise, and the cruise by acceleration for its W17 (2026-11-20).

**Exit criterion:** A cruise is refused within a station's reach (`NearStation`), and a ship lifted
off a pad by the docks is still within it, so a game that cruises from a dock first flies out; the
sample's trader did so in its own code, which Manifest would have copied. **Done** 2026-11-20:
`Space::ClearOf` gives the `Ai::Destination` out of the reach of the station the ship left, to
`kReachMargin` past it on the side of the body it is to cruise to and round the station's sphere by
`kReachClearance`, in the ship's frame, or none outside the reach. The sample's `CruiseTo` calls it
in place of its own, the same arithmetic, and every pinned hash held. Met: the space suite's flight
from a ship behind the hub ends past the reach towards Pell, its waypoints clear of the hub, where
the cruise is then accepted, with none outside the reach, for an unknown body or with no frame.
