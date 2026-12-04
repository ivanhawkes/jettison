---
title: 'Runtime architecture'
description: 'Phase 3'
date: '2026-11-11'
author: Ivan Hawkes
params:
    completionDate: '2026-11-11'
    due: null
    dependencies: null
    references:
        - p2-ep-ph00-the-first-plan-phases-0-to-13
---

Phase 3, runtime architecture.

<!--more-->

## Work

Done 2026-11-11. Scheduler and tick phases, the simulation/presentation split with a command queue,
events, the FSM utility, reflection, serialisation, VFS mounts, the resource manager, the definition
registry, input actions, the console. Filled in are `reflect` (types, fields, enumerations and
attributes over EnTT meta, with registration errors that hold in release builds), `serialise` (YAML
and binary archives over it, each tested as a round trip and against data that does not fit), `vfs`
(ordered mounts, shadowing, enumeration, and whole-file writes to the user mount), the `jobs` I/O
worker, `resource` (handles, reference counts, loads on the worker, hot reload), `ecs` (the
scheduler and the state machine), `sim` (the world, commands, saves, events, snapshots and the
stepper that runs it from frame time, and the definition registry), `input` (actions, contexts and
bindings) and the console and dev tools. The shell's frame is the scheduler's phases, and the scene
shows the simulation through proxies interpolated between its last two steps. Three pieces moved to
the phase that has a place for them: HOTAS axes and the mouse wheel to phase 7, with flight, and
loading rebinds from the user's settings to phase 8, with persistence.

## Exit criterion

Met: a world stepped from a command stream, saved part-way and loaded, carries on to the same bytes
as the original, and its state hash is pinned and the same in Debug, Release and under the
sanitisers. The smoke test still renders, through the phases, with validation enabled.
