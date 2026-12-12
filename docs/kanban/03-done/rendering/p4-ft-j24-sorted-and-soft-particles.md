---
title: 'Sorted and soft particles'
description: 'Smoke sorted on the GPU, soft at surfaces'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-12'
    due: null
    dependencies: null
    references: null
---

Sorted and soft particles, J24: an emitter that hides what is behind it (`opacity` above 0) is
drawn furthest first, sorted on the GPU after its step (`particles_sort.comp`, a bitonic sort of
view depth and slot in the `particles` pass, each 512-slot run in shared memory, larger emitters'
runs merged after); and an emitter's `soft` fades its particles over that many metres where they
near the opaque surface behind them, drawn by `particle_soft` in a transparent pass after the
opaque one that reads its resolved depth. Exit criterion as met: the render suite runs the sort's
source as C++ through the passes the renderer dispatches and matches a library sort for emitters of
1 to 65,536 slots, equal depths by slot and empty slots last, with the keys' sign and the soft fade
checked; the new `particles` reference view, captured on lavapipe, holds a 1,500-slot smoke column
seen through itself and a soft and a hard mist meeting the deck and a wall
([particles](../../../rendering-effects.md#particles)).

<!--more-->

## What was built

- **The sort.** `ParticlePool::Update` marks an emitter sorted (`GpuEmitter::layering.x`) when its
  opacity is above 0. The renderer lists the sorted emitters in view, and after the step dispatches
  their sorts side by side, a step of each between barriers (`ParticleSortPasses`): every run of 512
  slots sorted in one workgroup's shared memory, with its keys read from the pool, then for each
  merge wider than a run its steps across runs one dispatch each and its steps within a run in one.
  The order is a buffer beside the pool, 8 bytes a slot (1 MiB, `particle-order`), which
  `particle.vert` reads its instance's slot through.
- **Soft particles.** `ParticleEmitterComponent::soft` (a scene file's `particles.soft`, refused
  when negative or not finite) and `ParticleSoftFade` in `particles.glsl`. The pass list has a
  third plan: `soft-transparent`, the refracting frame's `transparent` pass without the opaque
  copy, which a frame with a soft emitter in view and no refractive draw runs. Both read the
  resolved depth (frame-set binding 22) and draw particles by `particle_soft`.
- **The reference.** `scene/particles.yaml` and the `particles` view; the `effects` frame's
  smoke is sorted too, 37 pixels within the fuzz, so its reference stands.

## Decisions

- Sorting follows opacity, with no switch: light alone needs no order, and smoke is wrong without
  one.
- Softness is off by default, so the frames without it keep the transparent draws in the opaque
  pass and store nothing more.
- The shared-memory runs take the largest emitter's sort from 136 dispatches to 36.
- A transparent surface's tinted shadow, this card's third row, moved to
  [J27](../../01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md): no scene needs it yet.
