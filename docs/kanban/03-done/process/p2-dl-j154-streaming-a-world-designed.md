---
title: 'Streaming a world, designed'
description: 'A study: what a large open world asks of us'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references:
        - p6-ft-j136a-terrain
---

How a world too large to load at once would work here, settled on paper before terrain or anything else stands on the
answer.

<!--more-->

Of all that a full engine may want this reaches furthest: scenes, saves, the simulation's step, the network and the
renderer. Building it waits for a game; knowing its shape keeps what is built before it from standing in the way.

## Built

**Done 2026-12-27.** The design, [streaming a world](../../../streaming-a-world.md): what a piece is, the simulation far
from anybody, collision, saves, the network, the far view and mods, each with what was rejected, and what today's code
makes hard, by file. No code changed.

## Decided

- **A piece is a place by name**, in two files: a definition the simulation reads, and a
  [group](../../01-to-do/content-and-mods/p2-ft-j144-groups-placed-as-one.md) that is only drawn. So a group gives the
  simulation nothing, which J144 had left open.
- **What has a state is in the world always.** Still ground alone comes and goes, by saved state and never by a camera.
- **The first form holds all the ground**, and streams only what is drawn.
- **A loose body stops at the edge of ground not held**, and goes on when it is (the user's).

**Met:** the document answers each question, the user agreed it, and the cards it calls for are written:
[J160](../../01-to-do/simulation/p1-ft-j160-authored-things-known-by-name.md) and
[J161](../../01-to-do/simulation/p3-ft-j161-ground-that-steering-does-not-go-round.md), with lines in J144, J136a and
J156.

**Not checked:** the memory figures come from reading Jolt's allocation and not from a run, and J161's fault from
reading `Steering.cpp`.

**Feature doc:** [streaming a world](../../../streaming-a-world.md).
