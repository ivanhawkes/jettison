---
title: 'A parallel scheduler'
description: 'Systems that do not conflict on several threads'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Systems in one phase that do not conflict run on several threads, to the same state hash.

<!--more-->

## What remains

The exit criterion's profile: a profiled phase run in parallel, its [state
hash](../../../glossary.md#state-hash) matching the one-thread run's, and whether it gains enough to
switch `SetParallelSystems` on by default. Measured when the lanes are quiet (the user's, 2026-12-22),
in a Release tree with Tracy, the same command stream in order and side by side:

```bash
cmake --preset clang-release -B build/profile -DJETTISON_PROFILE=ON && cmake --build build/profile
for run in order parallel; do
  tracy-capture -o build/j31-$run.tracy -s 70 &
  build/profile/source/samples/ground/ground --frame-step 0.0166667 --no-sound \
      --user-dir build/j31-$run --run "@3600 hash" --run "@3601 quit" \
      $([ $run = parallel ] && echo --parallel-systems)
  wait
done
tracy-csvexport build/j31-order.tracy > build/j31-order.csv      # each system's zone, and the step's
tracy-csvexport build/j31-parallel.tracy > build/j31-parallel.csv
```

The two runs log the same `The world's state hash is ... at step ...` line; the step's time is
compared between the CSVs. Manifest's executable takes the same flags, and its world is the one with
systems enough to gain. Before switching it on by default, each registered system's access is checked
complete (context values, entity creation; [the scheduler](../../../simulation.md#the-scheduler)).

## Progress (2026-12-22)

**Built.** `Ecs::Scheduler::Run(phase, registry, deltaTime, workers)` runs a phase in batches: each
system goes in the batch after the last one holding an earlier system (in run order) whose access
conflicts with its own or which a constraint puts ahead of it, so conflicting systems keep the
scheduler's order and the others commute. A batch of one runs on the caller, its loops still on the
workers; a batch of more runs on the pool through `ComputeInOrder`, so the first exception in run
order is rethrown, after each named type's storage is made (`Access::storages`), since making one
changes the registry's table of storages. `Jobs::WorkerPool` runs a `ParallelFor` called from a body,
of any pool, in place on its thread (`InBody()`), where it asserted before, so a system run beside
others keeps its own loops. `SimWorld::SetParallelSystems` steps on the world's own pool, the one
`ComputeThenApply` uses; the shell's `--parallel-systems` sets it, and its console's `hash` logs the
state hash and step for the profile's comparison.

**Decided** ([decisions](../../../decisions.md#simulation)): batches rather than a graph of ready
systems (one barrier a batch, the same batches every run); the world's existing pool, not another, so
a step never holds two sets of threads. The one-thread path stays the default: switching it on costs,
since a system beside others runs its own loops in place, and nothing checks that declared access is
complete (the test world's `mine` now declares the generator it draws from).

**Met so far.** `ecs`: two non-conflicting systems each wait for the other to start, and both see it
(they overlap); conflicting and constrained systems keep their order on 0, 1 and 5 workers, an
undeclared one alone; the first exception in run order of a batch is rethrown and no later batch runs.
`sim`: the trading world with a system whose `ComputeThenApply` runs beside another reaches the same
state hash at steps 20 and 40 in order and side by side, on 0, 1 and 7 workers. `jobs`: a body's own
`ParallelFor`, on its pool or another, runs every item on its thread. The ground sample, 237 steps
offscreen, logs the same hash with and without `--parallel-systems`. The suites the change reaches
pass in `clang-debug`, and `ecs`, `jobs`, `sim`, `host` and `app` under ThreadSanitizer
(`clang-tsan`), clean.

**Not built:** the shell's frame scheduler stays in order; nothing has asked for it side by side.

## What existed

`Ecs::Scheduler` ran a phase's systems in order on the calling thread, each declaring its access, and
`Ambiguities(phase)` listed the pairs whose access conflicts and which no constraint orders
([the scheduler](../../../simulation.md#the-scheduler)). The engine's threads are in
[architecture](../../../architecture.md#threading).

**Feature doc:** [simulation](../../../simulation.md).
