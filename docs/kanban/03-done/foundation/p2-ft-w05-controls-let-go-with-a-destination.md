---
title: 'Controls let go with a destination'
description: 'Steering''s last demand cleared for a cruise'
date: '2026-11-20'
author: Ivan Hawkes
params:
    completionDate: '2026-11-20'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Controls let go with a destination, for Manifest's W05 (4).

<!--more-->

The flight out of a station's reach, provisioned in Manifest's W05 (2026-11-20), where its travel
leaves a pad for a cruise, and the cruise by acceleration for its W17 (2026-11-20).

**Exit criterion:** A ship flown out of a station's reach by steering and then sent on a cruise kept
steering's last demand, so where nothing steered it on arrival, a ship waiting in a station's queue,
it flew off at that demand (Manifest's queued skiff at 86 m/s towards the station), where
`Ai::ClearDestination` and a lost destination let the controls go. **Done** 2026-11-20: a cruise and
a lane give up a ship's `Destination` as those do, its `FlightControls` reset; a ship with no
destination keeps its pilot's. The sample's traders' pinned hash moved for it, their runs unchanged.
Met: the space suite's steered ship comes out of its cruise let go and its piloted one keeps its
throttle; Manifest's queued ship waits where its cruise left it.
