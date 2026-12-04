---
title: 'The CPU frame'
description: 'The frame''s work spread over the worker pool'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references: null
---

The CPU frame, J72, placed as a reminder on 2026-11-30 and taken up on 2026-12-01; its first rounds
and J75 are the 2026-12-01 rows below.

<!--more-->

**The goal**, the user's of 2026-12-02: a scene of 10,000 entities, each with a mesh and a physics
body, under 2 ms of CPU time a frame, the physics step included, measured where the GPU cannot bound
it (`--window 480x270 --no-ambient-occlusion`), the reference frames unchanged; changed the same
day, after Codex's analysis put Jolt's update alone at about 2.8 ms for 10,000 awake bodies on eight
cores or more, to 2,000 entities, 1,000 of them put to sleep at the start (963 to 976 asleep as the
timed frames begin, the rest woken by the drifting rocks they touch, within the ±10% the user
allowed). **J72a, the belt benchmark** (`source/test/belt_benchmark.cpp`, `b8c0b0f`): the station
kit's scene with dynamic convex-hull rocks drifting and tumbling in the belt, each drawn by a proxy
the shell places from the snapshots, a step a frame (`--frame-step`); 17.0 ms a frame at 10,000.
**J72b, Jolt on several threads** (`21e13a0`), J07's first row: `PhysicsSettings::threads` gives a
world's step a `JPH::JobSystemThreadPool`, none by default; the contact recorder locks and keeps, of
two meetings of one pair, the one a total order puts last; Jolt's threads hold crash stacks (J11's
first row); Jolt is instrumented under ThreadSanitizer; 17.1 to 12.8 ms at 10,000, no gain past 7
threads. **J72c** (`4f5c6eb` to `034477f`), chosen by the user from Codex's analysis
(`build/reviews/j72-perf/round-1.md`): the world stepped beside the frame (`Game::StepsBesideFrame`,
the shell's `StepThread`, the stepper's `Accumulate`, `RunSteps` and `Publish`), the frame costing
the longer of the step and the drawing and showing the world a frame later, refused while a script
is loaded; proxies placed by quaternions from a snapshot slot table, their place their own runtime
state (`SimProxyComponent::shown`); snapshots captured into the memory they hold; and
`PhysicsWorld::Step` finding each storage once and reading each body back once, every pinned hash
unchanged. At 2,000 rocks the frame went from 2.51 ms to 1.54 to 1.61, 1.48 to 1.56, 1.35 to 1.40
and 1.11 to 1.19 ms.

**Exit criterion as met:** 1.20, 1.17 and 1.19 ms a frame over three runs of 300 frames on the 5060
Ti, 7 Jolt threads, the reference frames unchanged in the gate; the physics suite steps 1,000 bodies
on none, 1, 3 and 8 threads to the same hashes and contacts, clean under ThreadSanitizer; the app
suite steps a world in the frame and beside it to the same hash every frame, one frame apart in what
it shows, and fails every reach for the world after a failed step.

**Cross-review:** Codex, two runs at the user's word, `gpt-6.2-sol` at high effort: the first an
analysis, the second a review whose eight findings were answered
(`build/reviews/j72-perf/reply-2.md`): seven fixed in `034477f`, the eighth settled by the user.

**Left:** Codex's further cuts, a Jolt thread sweep on the full belt, a retained-body lookup and
cached gravity in the step, and capture in a cached order; a Jolt job system over the engine's own
workers.
