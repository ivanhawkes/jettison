---
title: 'Cruise by acceleration'
description: 'A cruise follows an acceleration profile'
date: '2026-11-20'
author: Ivan Hawkes
params:
    completionDate: '2026-11-20'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Cruise by acceleration, for Manifest's W17 (4).

<!--more-->

The flight out of a station's reach, provisioned in Manifest's W05 (2026-11-20), where its travel
leaves a pad for a cruise, and the cruise by acceleration for its W17 (2026-11-20).

**Exit criterion:** A cruise's time and its motion along its course follow an acceleration profile
its `Space::CruiseDrive` may give in place of the power law, for Manifest's slow mode
([D-090](../../../../../manifest/docs/decision-ledger.md#d-090)) while its fast Astralis keeps the
power law. **Done** 2026-11-20: `Space::CruiseProfile`, the drive's optional `profile`
(`Ai.CruiseProfile`): a boost acceleration for at most `boostSeconds` of the whole cruise, half at
each end, and a sustained acceleration between, turning at the midpoint; `CruiseSeconds` gives its
closed-form time and `CruiseCovered` the metres covered by a time. A profile's time rises as no more
than the distance's square root and a slow ship chasing a station round its planet may not settle in
the eight rounds, so a profiled cruise takes the fewest whole steps found, up from the solve's by
doubling and down by halving, in which it covers the course they give, and is placed along it as the
profile covers it, slowed to those steps; the `Cruising` keeps the profile it set out with.
`CheckCruiseDrive` refuses a profile of no boost, a sustained rate negative or past the boost,
negative boost seconds, neither above 0, or one not finite. An empty optional is left out of a save,
so a drive with no profile saves as before.

**Met:** in the space suite, a profile's times and covered metres match the closed form (2 g for 4
hours and 1 g between: 21,600 s over the distance of 2 hours of boost and one sustained each way;
short trips at the boost throughout; 12 g unmanned); a test profile takes Highport to Pell, 393,007
km, in 505.0 s, its hardest step 20,000.1 m/s² of a 20,000 boost (the positions' rounding), 5,000
m/s² sustained at a quarter of the way, ending at rest off Pell; a world saved mid-cruise on a
profile arrives at the hash the one saved does; each bad profile is refused; every pinned hash held.
