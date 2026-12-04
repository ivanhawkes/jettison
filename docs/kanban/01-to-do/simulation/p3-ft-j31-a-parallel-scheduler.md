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

Systems in one phase whose declared reads and writes do not conflict run on several threads, and
those that conflict keep the order the scheduler fixes, so a step ends in the same state, to the
hash, on any number of threads. It is done when a profiled phase runs in parallel and its [state
hash](../../../glossary.md#state-hash) matches the one-thread run's.

## Why

Every system runs on the main thread, one after another. It is deferred until a profile shows a
phase the main thread cannot run in its frame
([scope](../../../scope.md#runtime-core-and-platform)).

## What exists

`Ecs::Scheduler` runs a phase's systems in order on the calling thread
(`source/engine/ecs/include/jettison/ecs/Scheduler.h`). Each system declares its access, and
`Ambiguities(phase)` lists the pairs whose access conflicts and which no constraint orders: what a
parallel scheduler would have to keep apart ([the scheduler](../../../simulation.md#the-scheduler)).
The
engine's threads are in [architecture](../../../architecture.md#threading).

**Feature doc:** [simulation](../../../simulation.md).
