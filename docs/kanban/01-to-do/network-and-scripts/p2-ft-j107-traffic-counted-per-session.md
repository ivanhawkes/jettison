---
title: 'Traffic counted per session'
description: 'Bytes sent and received per session'
date: '2026-12-06'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Bytes and messages sent and received, per session and in all, so a game can measure what its
server's traffic costs.

<!--more-->

## What remains

`Net::Server` counts, for each session, the messages and bytes it sent and received, as sealed and
by channel (reliable or unreliable), and the totals since it started; `Net::Client` the same for
its one connection. A game reads them when it likes, as it reads a session's other state.

## Why

Manifest's [L01](../../../../../manifest/docs/kanban/01-to-do/hosting-and-recovery/p1-ft-l01-hardening-capacity-and-a-soak.md) measures what hosting costs before the server is offered to the
public. A new player's view, sent to each session once a second, is 89,618 bytes (measured
2026-11-28): about 2.9 MB/s at 32 sessions, 7.4 TB a month. Its compression
([J108](p2-ft-j108-snapshots-compressed.md)) and deltas ([J109](p2-ft-j109-snapshot-deltas.md)) are
judged by these counts.

## What exists

The bounds every resource a client can make the server spend has, and the snapshot's interval
([networking](../../../networking.md#bounds)); no count of what was sent.

**Feature doc:** [networking](../../../networking.md).
