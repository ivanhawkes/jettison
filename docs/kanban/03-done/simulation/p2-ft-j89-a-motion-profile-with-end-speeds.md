---
title: 'A motion profile with end speeds'
description: 'For Manifest''s L37: Transit::EndSpeeds'
date: '2026-11-28'
author: Ivan Hawkes
params:
    completionDate: '2026-11-28'
    due: null
    dependencies: null
    references: null
---

A motion profile with a speed at each end, for Manifest's L37.

<!--more-->

`Transit::EndSpeeds` along the way, closed-form `Seconds`, `Covered` and `Thrust` (the start's and
the end's apart, `EndThrust`), ends a profile cannot meet refused with their reason (`CheckEnds`:
`Backward`, `AbovePeak`, `Unreachable`), and the rest of each end's velocity carried by a drift off
the way (`SplitAlong`, `Drift`, zero at both ends). Ends at rest are bit-identical to before (24
pinned values); with end speeds time, way and thrust match a stepped integration; no hash pin, save
or reference frame moved ([transit](../../../transit.md#end-speeds),
[decisions](../../../decisions.md#transit))
