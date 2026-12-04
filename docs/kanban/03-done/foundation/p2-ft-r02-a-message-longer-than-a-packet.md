---
title: 'A message longer than a packet'
description: 'Stage 4''s review: messages past 64 KiB'
date: '2026-11-24'
author: Ivan Hawkes
params:
    completionDate: '2026-11-24'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

A message longer than a packet, for Manifest's Stage 4's review (4).

<!--more-->

Durable directories and a file lock, provisioned for Manifest's R02 (2026-11-24), and with them the
message longer than a packet that its Stage 4 review booked for the next engine change.

**Exit criterion:** Manifest's snapshot of the trading scenario was 63,567 bytes of the 64 KiB
`maxMessageBytes`, past it with ten resting orders, and the roadmap booked splitting and reassembly.
**Done** 2026-11-24 with a test and no code: a message is an ENet packet, which ENet splits into
datagrams and reassembles already, so the limit is a setting a game raises
(`Limits::maxMessageBytes`). Measured on loopback: a reliable message of 1 MiB arrives; an
unreliable one, its fragments sent at once into the receiver's 256 KiB socket buffer, arrived twenty
times of twenty at 192 and 256 KiB and never at 384 KiB or more. Past that a view wants deltas, not
provisioned ([architecture](../../../networking.md)).

**Met:** the `net` suite sends a 192 KiB snapshot and a 1 MiB reliable message and compares each
byte for byte, thirty runs of thirty.
