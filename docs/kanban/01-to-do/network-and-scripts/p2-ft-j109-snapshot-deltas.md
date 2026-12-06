---
title: 'Snapshot deltas'
description: 'A view as changes on an acknowledged one'
date: '2026-12-06'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j108-snapshots-compressed
    references: null
---

A view sent as its changes on the last one the client acknowledged, so an unchanged world costs
almost nothing to send.

<!--more-->

## What remains

The server keeps, for each session, the last snapshot the client acknowledged, and sends the next as
its difference from it; a client with no baseline, or one too old, is sent the whole view. The
difference is game-agnostic: the likely form is zstd with the acknowledged snapshot's bytes as its
dictionary (its "patch from" prefix), so the game's views need no diffing of their own; decided when
planned, against [J108](../../03-done/network-and-scripts/p2-ft-j108-snapshots-compressed.md)'s measurements. The memory a session
holds for it is bounded, one baseline each.

## Why

Manifest's choice of compression and deltas both for its views ([L01](../../../../../manifest/docs/kanban/01-to-do/hosting-and-recovery/p1-ft-l01-hardening-capacity-and-a-soak.md), 2026-12-06), for
guild servers of 50 to 60 players at once, and later larger ones: a view that changes little between
seconds is mostly what the client already has. Networking lists deltas as open
([networking](../../../networking.md#limits-and-open-work)).

## What exists

Snapshots on the unreliable channel, the newest kept ([networking](../../../networking.md#snapshots)).

**Feature doc:** [networking](../../../networking.md).
