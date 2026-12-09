---
title: 'Connections limited by address'
description: 'Connections and failed attempts by address'
date: '2026-12-09'
author: Ivan Hawkes
params:
    completionDate: '2026-12-09'
    due: null
    dependencies: null
    references: null
---

A server's bounds by client address, so one person cannot fill its waiting places with attempts and
keep players out.

<!--more-->

## What was built

Two fields of `ServerConfig`, each 0 for no bound, as before. `maxConnectionsPerAddress` is ENet's
own `duplicatePeers`: a connection from an address that already holds that many, admitted or not, is
ignored, as one past `maxPending` is. `maxFailedAttempts` counts the handshake's refusals of an
address within `failedAttemptWindow` (a minute); at the bound the address's new connections are
closed at once as the new `Reason::TooManyAttempts`, before they hold a place for the handshake, until
the oldest refusal ages out. A warning names the address when it reaches the bound. The `net` suite
covers both, the window's end included ([networking](../../../networking.md#bounds)).

## What was decided

- **Failed attempts alone count** (the user's, 2026-12-09): an admission does not, nor
  `ServerFull` or a client's own close, so a household reconnecting after a restart does not lock
  itself out.
- **A barred address is told why,** so a player who mistyped a token knows to wait, and the server
  spends one close on it, not a handshake.
- **The numbers are the game's:** Manifest's server file sets 10 connections and 4 attempts a minute
  ([L01](../../../../../manifest/docs/kanban/01-to-do/hosting-and-recovery/p1-ft-l01-hardening-capacity-and-a-soak.md)).

**Exit criterion, met:** an address past either bound is refused and the others admitted, in the
`net` suite.
