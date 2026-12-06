---
title: 'Snapshots compressed'
description: 'A view compressed before it is sealed'
date: '2026-12-06'
author: Ivan Hawkes
params:
    completionDate: '2026-12-06'
    due: null
    dependencies:
        - p2-ft-j107-traffic-counted-per-session
    references: null
---

A message compressed before it is sealed and expanded after it is opened, so a game's views cost
less to send.

<!--more-->

## What was built

`Wire::Packer`, one an end, holding zstd's contexts. A message of `kPackFrom` (512) bytes or more,
its kind included, goes as the engine's `Packed` kind when that shortens it: the kind of the message
it holds, then a zstd frame of its body at `kPackLevel` (1), its content size declared and no
checksum, since the seal proves every byte. A snapshot's step goes inside the frame
(`Wire::SnapshotBody`). Every send goes through it: `Server::Send`, `SendSnapshots` and
`Client::Send`. The receiver unpacks after opening: an admitted session's messages on the server,
everything on the client. It refuses a frame that declares no size, more than `maxMessageBytes`
less its kind, or does not expand to exactly what it declared, and a packed message holding another,
before allocating past the limit; the server closes the session (`BadMessage`) and the client drops
the packet. `maxMessageBytes` bounds the message as it expands, so a game's limit means what it did.

## What was decided

- **Measured on Manifest's views** ([L01](../../../../../manifest/docs/kanban/01-to-do/hosting-and-recovery/p1-ft-l01-hardening-capacity-and-a-soak.md), 2026-12-06): a new player's
  view, 89,771 bytes at day 0 and 162,269 at day 30, is 7,786 to 13,041 bytes at level 1, at 1.4
  GB/s; level 3 is within 2%, level 19 17% smaller at 2 MB/s. So level 1, and 512 bytes as the
  floor, below which a request or reply gains nothing.
- **One engine kind, not a flag byte,** so a short message's wire is unchanged.
- **Nothing negotiated at the handshake:** both ends are one build, and the wire changing breaks the
  build before, as any wire change does ([networking](../../../networking.md#the-wire)).
- **The hello is never packed,** and a pre-admission message is not unpacked: no credential is
  compressed, and nothing is expanded for a connection not yet admitted.

## Exit criterion, met

The net suite: "a message packed expands to itself, and one packed wrongly or past the limit does
not" (short and incompressible messages unchanged, a message over the limit refused, a frame past the
receiver's limit, cut short or nested refused), and "a long view and a long message go packed, arrive
whole, and cost their packed bytes" (a 50 KB view as a snapshot and as a message each way, arriving
whole, each costing under a tenth of its size in sealed bytes).

**Feature doc:** [networking](../../../networking.md#the-wire).
