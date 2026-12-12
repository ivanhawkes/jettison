---
title: 'Links joined while the world runs'
description: 'For Manifest''s L09: Transit::Link and FindRoute'
date: '2026-12-12'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

For Manifest's L09 (stargate expedition rules): links between places joined while the world runs,
saved with it, and routes over them; and an arrival in a frame through no exit.

<!--more-->

## What remains

- `Transit::Link`, a saved component joining two named places in frames, `Join` and `Through`.
- `Transit::FindRoute` over the links, deterministic, recomputed from the world's state.
- An arrival through no exit, from parts that exist (`Depart`, `ComeOut`), proved and documented.
- Tests in the `transit` suite as the engine's consumer; [transit](../../../transit.md) updated.

## Why

Manifest's [L09](../../../../../manifest/docs/kanban/01-to-do/space/p2-ft-l09-stargate-expedition-rules.md)
opens a lane between two places while the world runs, and an expedition arrives where no lane ends
([space plan](../../../../../manifest/docs/space-plan.md#connection-and-topology)).
