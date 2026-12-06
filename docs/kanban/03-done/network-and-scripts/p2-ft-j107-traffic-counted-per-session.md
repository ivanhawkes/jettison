---
title: 'Traffic counted per session'
description: 'Bytes sent and received per session'
date: '2026-12-06'
author: Ivan Hawkes
params:
    completionDate: '2026-12-06'
    due: null
    dependencies: null
    references: null
---

Bytes and messages sent and received, per session and in all, so a game can measure what its
server's traffic costs.

<!--more-->

## What was built

`Traffic` (`Protocol.h`): messages and their sealed bytes, each way by channel. Both ends count
every packet they send once ENet takes it and every packet they receive on a channel the engine
has, in `Wire::SendPacket` and `Wire::CountReceived`, so no send path can miss it.
`Server::SessionTraffic` gives an admitted session's, handshake included; `Server::TotalTraffic`
every connection's since the server started, closed and refused ones too; `Client::TotalTraffic`
the client's own. The engine's own messages (offers, hello, welcome, snapshots) count as the game's
do.

## What was decided

- **Sealed bytes, not the wire's.** ENet's headers, acknowledgements and resends are left to the
  host's accounting (systemd's `IPAccounting`): ENet's own totals are 32-bit and its per-peer
  ones are reset by its throttle, and what a game changes (a view's size, its compression, its
  deltas) is what the sealed count shows.
- **Read when the game likes,** as `Sessions()` is; the engine logs nothing of it.

## Exit criterion, met

The net suite's "traffic is counted as sealed, by channel, for each session, in all and at the
client": the handshake's two messages each way, a request's and a snapshot's sealed size to the
byte (kind, step and seal overhead), each end's count equal to the other's, and a closed session's
traffic kept in the server's total.

**Feature doc:** [networking](../../../networking.md#traffic).
