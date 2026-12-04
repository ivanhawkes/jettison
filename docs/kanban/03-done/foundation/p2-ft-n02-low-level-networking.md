---
title: 'Low-level networking'
description: 'N02: the net module over loopback'
date: '2026-11-20'
author: Ivan Hawkes
params:
    completionDate: '2026-11-20'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Low-level networking, for Manifest's N02 (4).

<!--more-->

The network row, as it was closed with Manifest's N02 (2026-11-20), the engine's provision first.

**Exit criterion:** The gaps N01's contract names, provisioned with an independent consumer over
loopback. **Done** 2026-11-20 ([architecture](../../../networking.md)): the `net` module, on ENet
1.3.18 and on libsodium through robinlinden's CMake build of it, static and fetched as the rest of
the set is (the user's, in place of N01's `devenv.nix`); both are in the dependency probe, ENet
opening a host on an ephemeral port and libsodium's BLAKE2b matching its empty-input test vector.
`Net::Server` and `Net::Client`, single-threaded and polled, with reliable-ordered and
unreliable-sequenced channels, a timeout, a peer limit of `maxSessions` plus `maxPending` and an
ephemeral port; the hello (protocol name, version, opaque credential, a binary archive) and the
game's `Verifier`, refusals carried as ENet's disconnect data (`UnknownProtocol`, `VersionMismatch`,
`BadCredential`, `ServerFull`), a handshake timeout, and nothing before admission (`BadMessage`); a
packet of a two-byte kind and its body under `Limits::maxMessageBytes`, which ENet's
`maximumPacketSize` drops before reassembly and `Send` refuses; a bounded per-session queue
(`InboundOverflow`); snapshots from a per-session `SnapshotView`, the step first, at most one a
`snapshotInterval`, in unreliable fragments. Bearer tokens: `GenerateToken`, `DigestToken`
(BLAKE2b-256) and `TokenMatches` in constant time.

**Met:** the `net` suite (six cases, stable over twenty runs) admits two clients that exchange
messages and are each sent only their own view at the step it was taken, once in the interval;
refuses an unknown protocol, an old version, a bad credential and a full server, and admits a
reconnection; closes a flood and passes on a game's `Revoked` and a client's own close; refuses to
send past the limit, a snapshot's step counted; and closes a raw ENet peer that sends no hello and
one that sends a message first. The scratch consumer (`source/test/consumer`, no Manifest code)
serves its race on an ephemeral port with a token's digest: a random token is `BadCredential`, a
wrong version `VersionMismatch` and a flood `InboundOverflow`, then the reconnected player places
its piece by request, the verifier's actor naming it, and its snapshot holds its piece and not the
other's.
