---
title: 'An emitter started warm'
description: 'A particle emitter''s warm start'
date: '2026-11-29'
author: Ivan Hawkes
params:
    completionDate: '2026-11-29'
    due: null
    dependencies: null
    references: null
---

An emitter started warm, a row of J24, placed by the user the same day: a particle emitter's `warm`
(`ParticleEmitterComponent::warm`, a scene file's `particles.warm`) makes its first frame active
born a lifetime of its rate, or as many as its `capacity` holds, spread through that time and moved
on as each would have been, by the births' existing spread (`GpuEmitter::previous.w`), so its slots,
emptied that frame, hold what a running emitter's would; no shader changed. The `effects` reference
frame's three-second wait for its smoke column is kept, its scene unchanged, so the nineteen frames
are untouched. Exit criterion as met: the render suite finds a warm emitter's first frame born two
seconds at 30 a second, the oldest nearly a lifetime old and the youngest new, the next frame back
to its rate, one with 40 slots born 40 over the 1.33 s they last, and a cold one born a frame's; the
scene suite reads and writes `warm` ([particles](../../../rendering-effects.md#particles))

<!--more-->
