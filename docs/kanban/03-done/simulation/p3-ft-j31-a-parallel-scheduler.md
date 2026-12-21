---
title: 'A parallel scheduler'
description: 'Systems that do not conflict on several threads'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-22'
    due: null
    dependencies: null
    references: null
---

Systems in one phase that do not conflict run on several threads, to the same state hash; profiled on
Manifest's world, they stay off by default.

<!--more-->

## Built (2026-12-22)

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

## Manifest's declarations (2026-12-22)

Checking each registered system's access complete was made part of this card (the user's,
2026-12-22). Every system in Manifest's hosted world was traced through its call tree, the engine's
eight with it.

**The engine's** (`8337f456`): steering, the portals and the passages emit events and did not name
`Sim::EventQueue`, a context value every emitter writes; steering reads `OnRails`, flight writes
`Thrust`, physics reads `RunTimeFrame` as it makes the frames. The docks destroy a berth given up
and a behaviour's task may apply any command, so both now declare nothing. A system that creates
entities declares nothing too, as one that destroys them does: creating changes the entity storage
that `valid()` and EnTT's own checks read, so naming `entt::entity` written left its readers
undeclared ([the scheduler](../../../simulation.md#the-scheduler)).

**Manifest's** (`a5fcc201` on `j31-manifest-systems`), each system and what changed:

| System | Change |
| --- | --- |
| `manifest.expiry`, `manifest.economy`, `manifest.brokers` | Nothing declared: each destroys the orders it retires (the brokers create them too) |
| `manifest.tenders`, `manifest.freight` | Nothing declared: they create and destroy tenders, bids, bonds and freight |
| `manifest.policy`, `manifest.seizure`, `manifest.purchases` | Nothing declared: their commands (`Requests::Act`) create and destroy orders, bids and organisations, and change the service's running request |
| `manifest.travel`, `manifest.helm` | Nothing declared: the engine commands they apply reach the docks, the lanes and cruise, and their star systems' caches |
| `gates` | Nothing declared: its service rule is the game's, reading what `space` cannot name, and a ship it sends enters its lane by `LaneTravel`'s command |
| `manifest.ports`, `manifest.frontier` | Nothing declared: each grows the world's content (`Identities::Grow`), which every system reads |
| `manifest.projects`, `manifest.extraction`, `manifest.colonies`, `manifest.lobbies` | Writes the event queue |
| `manifest.berths` | Reads `Identity`; writes the event queue |
| `cruise` | Reads `RunTimeFrame`, `GateSites`, `GeneratedSystem`; writes the event queue |
| `lanes` | Reads `RunTimeFrame`, `GateSites`, `GeneratedSystem`; writes `Velocity` and the event queue |
| `manifest.damage` | Writes `HardContact` |
| `manifest.observe` | Reads `Books`, the market's context value |
| `manifest.lifeSupport`, `manifest.pricing` | Complete as they were |

Manifest's `FromContent`, which a system reads its rules through, is made by the first system to ask
after the content grows, the others waiting for it. The new conflicts are ordered as the step already
ran (life support, damage and observe after the helm, ports after damage, observe after ports where
registered), so the order and every pinned hash are unchanged, and no pair is ambiguous.

## The profile (2026-12-22)

Manifest's client in a Release tree with Tracy (`clang-release`, `JETTISON_PROFILE=ON`), offscreen,
`--frame-step 0.0166667 --run "@3600 hash" --run "@3601 quit"`, in order and with
`--parallel-systems` (the world's default workers), each world with its NPC traders trading. The
step is the shell's `sim.step` zone, the world's simulation phase, over 3,601 frames:

| World | In order | Side by side | Speedup | Hash at step 3,589 |
| --- | --- | --- | --- | --- |
| `trading` | 62.1 us | 68.0 us | 0.91 | `0xaa5f3f6c491ea5f9` in both |
| `stargates` | 217.3 us | 224.4 us | 0.97 | `0x6098b283220cd97c` in both |

Most of the world's systems run alone, declaring nothing, and nearly all the rest emit events, so the
batches cost their barriers and share almost nothing: physics (25 and 104 us) and the economy (12 and
53 us), the largest, already share their loops over the workers in order.

**Decided** ([decisions](../../../decisions.md#simulation)): Manifest's world steps its systems in order
(Manifest's [D-190](../../../../../manifest/docs/decision-ledger.md#d-190)); the engine's default stays
off. Running whole systems side by side pays only where systems that commute do enough work apiece,
which neither the ground sample nor Manifest has today.

**Exit criterion:** a profiled phase run in parallel, its state hash matching the one-thread run's,
and the decision whether to switch it on by default. **Met** 2026-12-22: Manifest's simulation phase,
profiled in the trading and stargates worlds, reached the in-order hashes side by side and stepped
9% and 3% slower, so it stays off; Manifest's `policy` suite steps the trading world in order and side
by side on 1, 3 and 7 workers to the same hashes, 600 steps and six hours passed over; the engine's
`ecs`, `sim`, `spatial`, `physics`, `ai`, `transit`, `dock`, `host`, `app` and `sample-ground` suites
and Manifest's 111 pass in `clang-debug`.

## What existed

`Ecs::Scheduler` ran a phase's systems in order on the calling thread, each declaring its access, and
`Ambiguities(phase)` listed the pairs whose access conflicts and which no constraint orders
([the scheduler](../../../simulation.md#the-scheduler)). The engine's threads are in
[architecture](../../../architecture.md#threading).

**Feature doc:** [simulation](../../../simulation.md).
