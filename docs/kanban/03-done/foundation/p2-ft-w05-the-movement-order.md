---
title: 'The movement order'
description: 'dock and lanes ordered by an edge'
date: '2026-11-20'
author: Ivan Hawkes
params:
    completionDate: '2026-11-20'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Movement order, for Manifest's W05 (4).

<!--more-->

The movement order, provisioned ahead of Manifest's W05 (2026-11-20), the one gap its W02 named.

**Exit criterion:** `dock` and `lanes` both write `Transform` and `InFrame` with no edge between
them, so registration order decided theirs and, through `lanes`, `dock`'s against `cruise`
([Manifest's step](../../../../../manifest/docs/history/stage-4-trading-plan.md#the-step-in-order));
an edge between them, tested in an independent consumer that registers dock, lanes and cruise and
finds no conflicting pair in `Scheduler::Ambiguities`. **Done** 2026-11-20:
`Ecs::SystemDescription::afterIfRegistered` names systems one runs after when they are registered
and is not ordered against when they are not, for two optional modules neither of which depends on
the other; `Validate` does not ask for them, and one in another phase is refused as `after`'s is.
`lanes` runs after `dock` so, giving Manifest's `dock`, `lanes`, `cruise`; a world with lanes and no
docks, or docks and no lanes, is ordered as before. The sample attaches the lanes first, so its step
went from `lanes`, `cruise`, `dock` to `dock`, `lanes`, `cruise`, and every pinned hash held. Met:
the ecs suite orders a follower after a leader registered before or after it, validates it alone and
refuses a leader in another phase; the dock suite attaches physics, steering, the spatial index, the
docks, lanes and cruise in both orders and finds the three in that order and `Ambiguities` empty,
and failed with the edge taken out.
