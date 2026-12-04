---
title: 'Encryption'
description: 'Every message sealed with libsodium'
date: '2026-11-26'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references: null
---

Encryption, J01: every message sealed to keys made with the server's pinned key (neutral SDK)

<!--more-->

## As provisioned for Manifest

Encryption, the roadmap's J01, which Manifest needs before it hosts outside a trusted network (its
[D-081](../../../../../manifest/docs/decision-ledger.md#d-081), libsodium rather than TLS, which
does not run over UDP):

**Manifest task (stage):** L01, before a public host

**Exit criterion:** A key exchange in the hello, with the server's public key pinned by the client,
then every packet sealed, on the libsodium `net` already links. A client with the wrong key is
refused. The `net` suite and the consumer project run sealed. **Done** 2026-11-26: `Net::ServerKey`
(`GenerateServerKey`, `PublicKeyOf`), `ServerConfig::secretKey` and `ClientConfig::serverKey`; each
end offers a fresh Curve25519 key, the connection's keys mix the client's with the server's own and
its fresh one (`crypto_kx` twice, keyed BLAKE2b), the server's offer carries a proof sealed with the
connection's keys, and the hello, its credential with it, goes sealed only once the proof opens, so
a replayed hello does not open and no credential goes to a server that does not hold the key; every
message after is XChaCha20-Poly1305 under a counter shared by both channels, the channel its
additional data, each channel taking only a counter above the last it opened, and the last counter
used once, then nothing more sealed. The secrets the engine keeps are wiped once spent. A hello that
does not open is refused as `KeyMismatch`. ENet's headers stay plain
([networking](../../../networking.md#the-wire)).

**Met:** the `net` suite refuses a client pinning another server's key as `KeyMismatch` before its
credential is judged, and admits the pinned one; it seals a credential that does not appear in the
sealed bytes, opens it once, and refuses it replayed, on the other channel, damaged, late on the
unreliable channel, sealed by keys from another pinned key, and keys from a point of small order; it
seals and opens the last counter once and then refuses to seal; a raw ENet client is refused a hello
recorded on another connection; two raw impostor servers, one offering the pinned public key as its
fresh one and one proving a key of its own, are sent no hello and the client closes as
`KeyMismatch`; every earlier case passes sealed. Each new case fails when its fix is undone. A
four-round Codex cross-review found nine, each fixed: a counter that could wrap to a used nonce, a
wrong-key test decided by its counter, no test of a hello replayed on another connection, secrets
kept past their use, a hello sent before the server proved its key (the proof above), the last
counter's receiving side untested, the wire's description behind the code, a literal channel count
and a comment's order of checks. The consumer check refuses a client pinning another key and plays
its race sealed.
