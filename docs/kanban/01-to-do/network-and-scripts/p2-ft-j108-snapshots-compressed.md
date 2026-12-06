---
title: 'Snapshots compressed'
description: 'A view compressed before it is sealed'
date: '2026-12-06'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j107-traffic-counted-per-session
    references: null
---

A message compressed before it is sealed and expanded after it is opened, so a game's views cost
less to send.

<!--more-->

## What remains

A message past a size is compressed with zstd (the engine's own, 1.5.7) before it is sealed, and
expanded after it is opened; the receiver bounds the expanded size by `Limits::maxMessageBytes`
before expanding, so a small message cannot claim a large one. Both ends agree on it at the
handshake. The level and the size past which it is worth it are measured on Manifest's views first
([J107](../../03-done/network-and-scripts/p2-ft-j107-traffic-counted-per-session.md)'s counts), at step 0 and in a grown world.

## Why

Manifest's views are its bandwidth ([L01](../../../../../manifest/docs/kanban/01-to-do/hosting-and-recovery/p1-ft-l01-hardening-capacity-and-a-soak.md), the user's choice of compression and deltas
both, 2026-12-06): typical servers of 4 to 10 players, guilds of 50 to 60 at once. A view is names
and numbers that repeat, which compresses well, and a compressed view also stays further under the
256 KiB an unreliable message crosses whole.

## What exists

zstd linked privately into `vfs` for packs ([build and gates](../../../build-and-gates.md)); the seal and
the wire ([networking](../../../networking.md#the-wire)).

**Feature doc:** [networking](../../../networking.md).
