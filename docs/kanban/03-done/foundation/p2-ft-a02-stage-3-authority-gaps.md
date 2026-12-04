---
title: 'Stage 3 authority gaps'
description: 'A02 to A07: state, registry and commands'
date: '2026-11-19'
author: Ivan Hawkes
params:
    completionDate: '2026-11-19'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Stage 3 authority gaps, for Manifest's A02–A07 (3).

<!--more-->

The Stage 3 authority row, as it was closed with Manifest's Stage 3 (A07, 2026-11-19).

**Exit criterion:** Each gap Manifest's Stage 3 demonstrates in the world's state, its
serialisation, the definition registry or commands is provisioned here with an engine fixture before
Manifest consumes it. A02 to A07 named none: the hosted state, its admission ledger, provisioning,
cargo, queries and the console are Manifest's on `SimWorld`'s registry, services, saved command
queue and recording, all on pin `30ea3f3`. A07 closed the stage, its save and replay pinned to one
hash in every Manifest gate build ([Manifest's delivered
contract](../../../../../manifest/docs/history/stage-3-authority-plan.md#delivered-a07-2026-11-19)).
The stage's cross-review (2026-11-19) demonstrated one: a service could not check its state against
the commands a save queues, so Manifest's request ledger loaded beside a queue it did not match.
`Sim::WorldService::Load` is now given the queued commands, in the order they will run, held by the
`sim` suite's service that refuses a queue it does not expect, the world left as it was.
