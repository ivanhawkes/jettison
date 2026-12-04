---
title: 'Rails placed once a body'
description: 'Orbits evaluated once a body a step'
date: '2026-11-20'
author: Ivan Hawkes
params:
    completionDate: '2026-11-20'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Rails placed once a body, for Manifest's L26 (4).

<!--more-->

The rails placed once a body, provisioned in Manifest's L26 (2026-11-20), the console's long step.

**Exit criterion:** A cruising step of Manifest's trading fixture took 26 µs in a release build,
about 45% of it evaluating orbits: physics placed every entity on rails by its body's orbit, chain
and all, so a station's pads, decks and buggies evaluated the same station dozens of times a step.
**Done** 2026-11-20: the physics step places each rails body once, at the step's end, for everything
riding on it, with the same arithmetic, so a placement is the same to the bit; the cruising step is
13 µs, Ore to Brine about 4 min 50 s of a release build. What is left is spread: Jolt's update of
each frame's world, the docks, the spatial index, the cruise's placing.

**Met:** the physics suite's hall carries three plates on one lift's rails and places the lift once
a step; every pinned hash held.
