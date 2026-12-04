---
title: 'A station''s reach after physics'
description: 'The reach tested where physics placed a ship'
date: '2026-11-22'
author: Ivan Hawkes
params:
    completionDate: '2026-11-22'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

A station's reach where physics placed it, for Manifest's W21 (4).

<!--more-->

Manifest's W21 slice 4, its policy choosing the burn per hour, sent traders between the stations of
one orbit, and found one engine gap, provisioned (2026-11-22).

**Exit criterion:** A ship flown out of a station's reach by a game's system after physics is
accepted for its cruise. Manifest's ships leaving Ore Vale for Highport or Steppe, on Ore's one
orbit, reached `ClearOf`'s point, 3,063 m from the station as placed, and stayed there: physics
places every `Transform` for the step's end and `ClearOf` measured them against the bodies at the
clock's `Now`, a step before, when Ore was some 500 m back on its way round the star, so the ship
was 2,543 m out of a 2,763 m reach and given the same flight again. **Done** 2026-11-22:
`PhysicsWorld::PlacedAt`, the end of the last step or skip physics placed for, none after a start or
a load, when it is `Now`; `ClearOf` and `Cruise`'s refusals near a station and already there measure
at it. A cruise's course keeps the clock's `Now`, as its steps count from it.

**Met:** in the space suite, a system after physics puts a ship 10 m outside the reach of a station
as placed, behind it as it goes, which moves over 100 m in the step; it is given no flight and its
cruise is accepted, and without the change both fail. Every suite and every pinned hash held.
