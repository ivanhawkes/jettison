---
title: 'Snapshot deltas'
description: 'A view as changes on an acknowledged one'
date: '2026-12-06'
author: Ivan Hawkes
params:
    completionDate: '2026-12-06'
    due: null
    dependencies:
        - p2-ft-j108-snapshots-compressed
    references: null
---

A view sent as its changes on the last one the client acknowledged, so an unchanged world costs
almost nothing to send.

<!--more-->

## What was built

Each snapshot carries its sequence, numbered from 1 a session, after its step. The client
acknowledges each snapshot it takes with the engine's `Acknowledge` on the unreliable channel, and
keeps its last `Wire::kKeptViews` (4) views. The server keeps, a session, the views sent since the
newest acknowledged one, four at most; once one is acknowledged, the next goes as the engine's
`Delta`: step, sequence, the baseline's sequence, then the view as a zstd frame with the baseline as
its prefix (`Wire::Packer::Delta`, `Apply`). Nothing acknowledged, or the baseline dropped past
four, and the view goes whole, packed as [J108](p2-ft-j108-snapshots-compressed.md) packs it. The
client rebuilds the view before the game sees it, so `ClientEvent::Snapshot` is unchanged; a delta
whose baseline it does not hold, or that does not expand within the limit, is dropped. An
acknowledgement that does not read closes the session (`BadMessage`); one late or of a view not kept
changes nothing.

## What was decided

- **zstd's prefix, not a diff of the game's:** on Manifest's views a delta is 37 to 65 bytes where
  the whole packs to 7,786 to 13,041 ([L01](../../../../../manifest/docs/kanban/01-to-do/hosting-and-recovery/p1-ft-l01-hardening-capacity-and-a-soak.md), measured 2026-12-06), and the engine
  knows nothing of a view's shape.
- **Sequences name the views, not steps,** so two views taken at one step are never confused.
- **Four kept at each end:** the client receives in order, and at most three after the baseline the
  server names, so it always holds it; and a session's memory for deltas is bounded at four views.
- **Acknowledged on the unreliable channel:** a lost acknowledgement only keeps an older baseline.

## Exit criterion, met

The net suite's "a view goes as a delta on the one the client acknowledged, and whole once that is
dropped": a 50 KB view whole and packed, then, once acknowledged, deltas under 200 sealed bytes; with
the client silent, deltas on the same baseline until a fifth view drops it, then whole again; every
view the client saw equal to the one sent. The traffic case counts the acknowledgement.

**Feature doc:** [networking](../../../networking.md#snapshots).
