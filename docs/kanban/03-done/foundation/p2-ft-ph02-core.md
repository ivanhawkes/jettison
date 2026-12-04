---
title: 'Core'
description: 'Phase 2'
date: '2026-11-10'
author: Ivan Hawkes
params:
    completionDate: '2026-11-10'
    due: null
    dependencies: null
    references:
        - p2-ep-ph00-the-first-plan-phases-0-to-13
---

Phase 2, core.

<!--more-->

## Work

Done 2026-11-10. Assertions, logging, Tracy, configuration, string IDs, math additions,
deterministic RNG, clocks, platform paths. `core` is filled in (logging over spdlog, assertions
reported through it, string IDs and hashing pinned to reference values, layered configuration), and
so are `math` (bounds and intersection tests in float and double, splines, easing, PCG32, noise and
tangents), `profile` (Tracy zones, frame marks and plots), `time` (the real and simulation clocks,
the fixed-step accumulator, the calendar) and `platform` (XDG paths, the executable path, and the
start-up CPU check, five phases early). Two pieces moved to the phase that has a place for them: GPU
zones to phase 4, with the pass list, and the app shell's move to `Log.h` to the smoke test's move.

## Exit criterion

Met: the math and RNG suites pass, the RNG checked against PCG32's published output and its
distributions and the noise against recorded values.
