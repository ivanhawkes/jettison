# Review: net

Reviewed at `7f012cb0`, 2026-12-08, by Fable at high effort.

The module is in good order: the handshake, the seal, the bounds and the snapshot deltas do what
`docs/networking.md` says, a failing socket costs a log line and nothing more, and the suite speaks raw ENet
to the server where the engine's own client would not. The one thing most worth doing is to take the name
lookup out of `Client`'s constructor, the module's only call that blocks: with silent name servers it held
the caller for 20 s. The one defect is a client told to disconnect before it has connected, which never
closes.

## Findings

### 1. [resilience] [high] `Client`'s constructor blocks its caller while a host name resolves

**Fixed 2026-12-09.**

- **Where:** `source/engine/net/src/Client.cpp:210-213`, `Client::Client`; the contract in
  `source/engine/net/include/jettison/net/Client.h:17-18` and `:58-60`. Manifest's
  `source/apps/client/src/ClientModel.cpp:536-559` (`Redial`) and `ServerPicker.cpp:78`.
- **Now:** `enet_address_set_host` is `getaddrinfo` (ENet's `unix.c:117-126`), which returns when the name
  servers answer or its tries run out, and the constructor throws when they do not. Every other call keeps
  the promise in `Server.h:73-75`, that the game decides when the network runs and `Poll` never waits
  longer than asked; this one does not. Manifest's client dials on its frame, and dials again each second
  while it remakes a lost connection, which is when name servers are likeliest to be silent. The frame stops
  for the lookup; then the throw is caught as "The server cannot be dialled again" and redialling is given up
  for good (`m_dial = nullptr`), since a throw cannot tell a network that is down from a name that is wrong.
  A dotted address does not block.
- **Better:** Resolve inside the client, off the caller's thread, and report a failure as every other is, in
  a `Closed` event. The constructor parses a dotted address at once (`enet_address_set_host_ip`); for a name
  it starts a detached thread that owns its answer through a `shared_ptr`, since a lookup cannot be
  cancelled and `std::async`'s future would hold the destructor as long. `Poll` connects when the answer is
  in, and closes with a new `Reason::Unresolved`, which never crosses the wire, when there is none. The
  constructor then throws only for a key that is not one. Manifest's `Redials` takes `Unresolved` as it
  takes `Closed`, and the picker's `UnknownHost` comes from the event. If a thread in `net` is not wanted,
  the lesser change: `Client.h` says that a name blocks, and the game resolves once and redials the dotted
  address. Which of the two is the developer's choice.
- **Checked:** `build/reviews/modules/net/resolve.sh` (`probe.cpp resolve`), against the built library, in a
  network namespace whose default route leads nowhere, with this machine's two name servers: the constructor
  over `play.example.com` threw after 20.02 s, and over `127.0.0.1` took 0.00 s. Manifest's `Redial` was
  read, not run so.
- **Effort:** medium: `Client.cpp`, `Client.h`, a reason in `Protocol.h` and `ReasonName`, two tests,
  `docs/networking.md`, and in Manifest `Redials`, `Dial` and the reason's text.

### 2. [bug] [medium] `Client::Disconnect` before the transport connects leaves a client that never closes

**Fixed 2026-12-09.**

- **Where:** `source/engine/net/src/Client.cpp:312-316`, `Client::Disconnect`; the contract in
  `source/engine/net/include/jettison/net/Client.h:82-83`.
- **Now:** `Disconnect` calls `enet_peer_disconnect_later` whatever the peer's state. On a peer that has not
  yet connected ENet sends one unsequenced disconnect, resets the peer and raises no event (ENet's
  `peer.c:592-602`, `:554-571`). The client is left as `Connecting` with a peer that is no longer one:
  `Poll` returns nothing for ever, `Closed()` stays false, and the timeout that would have closed it went
  with the reset. It is what a player does by cancelling a dial to a server that does not answer. Manifest's
  callers poll once and destroy the client (`tools/console/ManifestConsole.cpp:1588-1590`,
  `apps/client/main.cpp:82-96`), so none hangs today; a caller that polls until `Closed()`, as the suite's
  `ClosedWith` does, would.
- **Better:** Close such a client at once and say so at the next `Poll`, so that `Disconnect` always ends
  in one `Closed` event:

  ```cpp
  // ENet resets a peer that has not connected and reports nothing of it, so the closing is said here.
  if (m_pImpl->pPeer->state != ENET_PEER_STATE_CONNECTED)
  	return m_pImpl->Abandon(Reason::Closed, m_pImpl->pending);
  ```

  with `pending` a `std::vector<ClientEvent>` that `Poll` hands back first, before its early return for a
  closed client. `Client.h` then says that a `Closed` event follows `Disconnect`, which it does not now.
- **Checked:** `probe.cpp early`, with `timeout` at 500 ms and nothing listening. A client left alone closed
  after 0.50 s. One told to `Disconnect` as it was made had not closed after 3 s of polls: `Closed()`
  false, `Admitted()` false.
- **Effort:** small: `Client.cpp`, a line in `Client.h`, and the test of finding 4.

### 3. [structure] [medium] A verifier refuses only as `BadCredential`, so Manifest admits a session to close

- **Where:** `source/engine/net/include/jettison/net/Server.h:64-67`, `Verifier`;
  `source/engine/net/src/Server.cpp:103-104`, `Greet`. Manifest's
  `source/game/remote/src/Server.cpp:153` and `:182-191`.
- **Now:** The verifier returns `bool`, and `false` is `BadCredential`. Manifest's verifier knows a second
  reason, an actor already holding its three sessions, and cannot say it. So it answers `true`, marks the
  session `overCap`, lets the engine welcome and admit it, and closes it as `ServerFull` when the
  `Admitted` event comes round: a field, a branch and a comment that says why ("Admitted by the engine,
  whose verifier can refuse only as BadCredential, so closed here"). The client is admitted and then closed,
  where every refusal of the engine's own closes it unadmitted. A game with a ban list, or a server under
  maintenance, would write the same detour.
- **Better:** The verifier names its refusal, and `nullopt` admits:

  ```cpp
  // nullopt admits; a reason refuses with it, as the handshake's own refusals do.
  using Verifier =
      std::function<std::optional<Reason>(SessionId, std::span<const std::byte> credential)>;

  if (const std::optional<Reason> refusal = verifier(session.id, hello.credential))
  	return Close(session, *refusal, nullptr);
  ```

  A `bool` does not convert to it, so every verifier fails to build until it is changed. Manifest's returns
  `ServerFull` at the cap, and `overCap` and its branch go.
- **Checked:** read both ends. The suite's fixture, the consumer (`source/test/consumer/main.cpp:239-251`)
  and Manifest are the only verifiers.
- **Effort:** small: `Server.h`, one line of `Server.cpp`, the fixture in `NetTests.cpp`, the consumer,
  Manifest's `Verify` and `Poll`, and the handshake's list in `docs/networking.md`.

### 4. [tests] [medium] No test closes a silent peer, cancels a dial or has a view decline

- **Where:** `source/engine/net/tests/NetTests.cpp`; the code is `Server.cpp:238-239` and
  `Client.cpp:226-227` (`enet_peer_timeout`), `Server.cpp:375-378` (a view's `nullopt`) and
  `Client.cpp:312-316`.
- **Now:** Three behaviours a game leans on are run by no case:
  - **A peer gone silent.** `Limits::timeout` is what ends a session whose client crashed or lost its
    network, and what frees one of an actor's three places in Manifest. No case waits on one: the only
    timeout in the suite is the handshake's. With both `enet_peer_timeout` calls deleted the suite would
    still pass, and ENet's own 5 to 30 s would decide. The documents also give the figure as 5 s, where it is
    5 to 10: ENet checks at a resend, and the time between resends doubles (ENet's `protocol.c:1367-1386`).
    The probe saw an admitted session close at the server 6.68 s after its route went, and a client that never
    connected close after 7.51 s.
  - **A view that returns `nullopt`.** Manifest's publish makes a few views a call and declines the rest
    (`game/remote/src/Server.cpp:284-285`), which rests on a declined session being asked again at the next
    call and not an interval later. No view in the suite declines, or disconnects a session as it runs, which
    `docs/networking.md` also promises.
  - **A dial cancelled**, finding 2.
- **Better:** Three short cases on the fixture. With `limits.timeout` at 200 ms at both ends: admit a client
  and stop polling it, and the server reports `Closed` within the second; stop polling the server, and the
  client does. A view that declines one of two sessions, called again inside the interval: the declined one
  is asked and sent, the other is not asked. A client told to `Disconnect` before any poll: `Closed`
  follows. `docs/networking.md` and `Protocol.h:94-95` say "5 s, and up to twice that".
- **Checked:** `rg -n 'nullopt|timeout|Disconnect\(' tests/NetTests.cpp`: no view returns `nullopt`, no
  `timeout` is set, and the one `Client::Disconnect` follows an admission. The times are
  `probe.cpp client-down` and `server-peer-gone`, in a network namespace (`run.sh`). The suite with the
  calls deleted was not run: no code was changed.
- **Effort:** small: `NetTests.cpp` and two sentences of the documents.

## Looked at and sound

- **The suite** builds and passes (`ctest -R '^net$'`, 0.42 s).
- **A socket that fails.** `Poll` logs an Error and carries on; I expected a line a poll and a server held up
  by one peer, and found neither. With no interface up a client logged 4 lines in 748 polls and closed by its
  timeout. With two sessions and the route to one taken away, the server logged 10 lines in 6.7 s, and the
  other session's 89 requests arrived with no gap over 0.12 s (`probe.cpp client-down`,
  `server-peer-gone`): ENet fails only the call in which a send to that peer falls due. A signal during the
  wait is not a failure (ENet's `unix.c:555`).
- **The unreliable channel's 16-bit sequence.** Nothing reliable is sent on it to reset the count, but ENet
  sends every 65,535th packet reliably itself (`peer.c:137`, `:207`), and the seal binds the channel, not
  the flag, so that packet opens.
- **The seal against ENet's ordering.** Both channels deliver in the order sent or drop
  (`peer.c:725-787`, `:906-912`), and the counter is taken as a packet is queued, so no packet of the
  engine's own fails to open: the server's closing of a session whose packet does not open is never set off
  by loss, duplication or ENet's throttle.
- **The delta's window.** With four views kept at each end, the server's fourth delta on a baseline is made
  before the baseline is dropped, and the client still holds it when that delta arrives, as it drops its
  oldest only after it applies. `acknowledged` set means `sent.front()` is the baseline, on every path.
  zstd takes up a prefix as a frame starts, so a failed frame leaves none behind for the next.
- **Sessions and peers.** A session's node never moves, `peer->data` is cleared on every path that erases
  it, a packet for a peer still closing is counted and dropped, and a view or a verifier may disconnect
  sessions as it runs.
- **Manifest's use** matches the contract: it polls between steps, drains each queue, sets one limit at both
  ends and stops through `Closing`. `docs/networking.md` matches the code but for the timeout's figure
  (finding 4) and its source list, which leaves zstd out of what the module links.
