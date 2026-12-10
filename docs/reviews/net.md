# Review: net

Reviewed at `e8a0a628`, 2026-12-10, by Sol at high effort.

The handshake and ordinary message exchange are in good order, and the earlier fixes for name lookup
and cancellation before connecting hold. The most valuable change is to fall back to a whole snapshot
when a delta will not fit, since the client can otherwise stop seeing updates for as long as that view
persists.

## Findings

### 5. [bug] [medium] A delta over the limit can stall snapshots that fit whole

**Fixed 2026-12-10.**

- **Where:** `source/engine/net/src/Server.cpp:207-228` (`Snapshot`) and `:439-458` (`SendSnapshots`).
- **Now:** The size check admits a whole view that fits with its kind, step and sequence. With an
  acknowledged baseline, the server then tries a zstd frame with one more sequence in its header.
  A changed view that compresses poorly can fit whole but exceed the limit as a delta. The server logs
  that the view itself is too large. The rejected send leaves the same baseline and sequence in place,
  so every later attempt can make the same choice and the client keeps showing its last view.
- **Better:** Check the framed delta's size before constructing its packet. If it exceeds the limit,
  fall through to the existing whole snapshot path. Put the two header sizes in `Wire.h` and use them
  for both decisions and the client's expansion limit. Test a view that fits exactly as a whole after
  an unrelated baseline has been acknowledged. This preserves J109's delta format and baseline rules.
- **Checked:** `build/reviews/modules/net/ordinary.cpp` sent a 65,522-byte view over loopback with the
  65,536-byte default limit. The client got it on a fresh session. On a session with an acknowledged
  baseline, the server logged it as over the limit and the client got no update.
- **Effort:** small, in the snapshot send path, the wire constants and the loopback suite.

### 6. [bug] [medium] A second client disconnect cancels an orderly close

**Fixed 2026-12-10.**

- **Where:** `source/engine/net/src/Client.cpp:388-403` (`Disconnect`) and
  `source/engine/net/include/jettison/net/Client.h:83-85` (queued messages go before the close).
- **Now:** The first call starts a graceful ENet close. The next call sees a peer in
  `DISCONNECT_LATER` or `DISCONNECTING` and takes the new cancellation path for a dial. Resetting
  the peer discards its outgoing queue, including the close. The next client poll reports `Closed`
  while the server can still hold the session until its transport times out.
- **Better:** Leave an ENet peer already closing to finish the first request. Reserve the reset for a
  dial that still has no connected transport. Test two calls before polling with one queued reliable
  message, and require the server to receive that message and observe the close.
- **Checked:** `build/reviews/modules/net/ordinary.cpp` called `Disconnect` twice on an admitted client
  with one queued reliable message. The client reported closed immediately, the message never reached
  the server, and the server still listed the session. One call delivered the message and closed at
  both ends. ENet's `peer.c:592-601` handles both connected and disconnect-later peers.
- **Effort:** small, in `Client::Disconnect` and the loopback suite.

### 3. [structure] [medium] The verifier admits Manifest's fourth session before it can refuse it

**Fixed 2026-12-10:** a `Verifier` returns `std::optional<Reason>`, nullopt admitting, and `Reason`
gained `LockedOut`; Manifest refuses its actor cap as `ServerFull` and keeps state only for an approval.

- **Where:** `source/engine/net/include/jettison/net/Server.h:75-78` (`Verifier`),
  `source/engine/net/src/Server.cpp:146-164` (`Greet`), and
  `../manifest/source/game/remote/src/Server.cpp:145-159` (`Verify`) and `:187-203` (`Poll`).
- **Now:** A verifier can return only true or false, and false means `BadCredential`. Manifest's
  fourth session has a valid token, so Manifest records it as `overCap`, the engine queues its
  welcome and counts it as admitted, and Manifest closes it as `ServerFull` when it gets the event.
  Since the engine drains its poll before handing back events, another hello in the same poll can
  see a full server because of that temporary admission.
- **Better:** Let the verifier return `std::optional<Reason>`, with an empty result admitting. In
  Manifest, return `ServerFull` at the actor cap and create actor state only for an approval.
  Preserve D-082's three-session policy and J112's exemption of `ServerFull` from failed attempts.
  Test an actor-cap refusal with one global slot left and another actor connecting in the same poll.
- **Checked:** `build/reviews/modules/net/callbacks.cpp` used the same admission pattern with four
  global slots. The fourth session took the last slot and a second actor's hello in the same poll
  was refused as full. Read the consumer's verifier at `source/test/consumer/main.cpp:239` and
  Manifest's test at `../manifest/source/game/remote/tests/RemoteTests.cpp:789-806`. That test checks
  the game welcome and final reason, then connects the other actor after the refusal.
- **Effort:** small, across the verifier type, its callers and tests, and the handshake documents.

### 4. [tests] [medium] Silent admitted peers and declined views still have no suite coverage

**Fixed 2026-12-10.**

- **Where:** `source/engine/net/src/Client.cpp:87-94` (`Connect`),
  `source/engine/net/src/Server.cpp:289-296` (`Handle`) and `:424-450` (`SendSnapshots`).
  The relevant cases are in `source/engine/net/tests/NetTests.cpp:388-445` and `:718-737`.
- **Now:** The timeout test covers a client whose connection goes unanswered. It would pass if the
  server stopped setting the timeout on admitted peers. The view test only returns bodies, so a
  regression that advances the interval for a declined view would pass. Manifest counts on declined
  sessions being asked again to spread view generation across its loop
  (`../manifest/source/game/remote/src/Server.cpp:285-303`).
- **Better:** Admit two ends with a short timeout, then stop polling one without destroying it. Test
  that the other reports `Closed`, in both directions. Decline one of two eligible views and check
  that an immediate second call asks only the declined session. Cover the documented case of a view
  disconnecting a session during the callback. Describe the timeout in `docs/networking.md:184-190`
  and `source/engine/net/include/jettison/net/Protocol.h:93-103` in terms of missed acknowledgements
  and ENet's retry checks, since time also passes before an idle peer sends a ping.
- **Checked:** The suite search found the pre-connect timeout and the new cancellation test.
  `build/reviews/modules/net/coverage.cpp` stopped polling each side in turn after admission.
  With a 200 ms setting, each surviving end reported `Closed` after about 814 ms. ENet checks elapsed
  time when a reliable command falls due for retry (`protocol.c:1356-1389`). `callbacks.cpp` confirmed
  that the removed session was skipped and the immediate second call asked only the declined one.
- **Effort:** small, in the loopback fixture and the timeout contract.

### 7. [dry] [medium] Six formats implement the same unsigned little-endian conversion

**No longer holds 2026-12-10:** the DRY audit's H4 put the little-endian load and store in
`core/Bytes.h`, which the wire, the seal, the archive, packs, textures and audio now use.

- **Where:** `source/engine/net/src/Wire.cpp:43-55` (`PutLittleEndian`, `GetLittleEndian`) and
  `source/engine/net/src/Seal.cpp:36-48` (`PutCounter`, `GetCounter`).
- **Now:** The seal's counter repeats the wire's unsigned little-endian conversion at width eight.
  The same conversion appears in `source/engine/serialise/src/BinaryArchive.cpp:119` (`Store`),
  `:424` (`Reader::Unsigned`), `:813` (`PutUnsigned`) and `:976` (`Emit`'s local writer);
  `source/engine/vfs/src/Pack.cpp:112` (`Put`) and `:132` (`Cursor::Take`);
  `source/engine/render/src/Texture.cpp:140` (`LittleEndian`) and `:198` (`PutLittleEndian`);
  `source/engine/audio/src/AudioSystem.cpp:233` (`LittleEndian32`); and
  `../manifest/source/game/host/src/Journal.cpp:137` (`Framed`) and `:156` (`ReadFile`).
  Each format owns its bounds and layout, and also keeps its own conversion loop.
- **Better:** Put a pair of little-endian load and store functions for unsigned integers in core.
  Take a field's byte span, with its width limited to the integer's size. Keep each format's range
  checks and layout at the call site. The archive writer can share the same primitive when its two
  layout emitters are consolidated, as called for in the serialise review.
- **Checked:** Searched both source trees for the endian helpers and byte shifts and read each
  production copy above. The existing `BinaryReader` and `BinaryWriter` do the conversion inside an
  archive, and the packet counter and journal checksum are raw fields.
- **Effort:** medium, across core, the listed formats and their byte-compatibility tests.

## Looked at and sound

- The locked `clang-debug` build and `net` suite passed in the devenv shell. The suite took 1.46 s.
- Hostname resolution runs off the caller's thread and returns `Unresolved` from `Poll`. The tests
  cover `localhost`, a failed lookup and cancellation before either kind of dial connects. Manifest's
  redial policy handles `Unresolved` and its server picker has text for it.
- The snapshot window keeps the baseline through its last usable delta and returns to a whole view
  after eviction. The unreliable fragmentation test's sealed view measures 32,915 bytes after
  packing, above ENet's 1,392-byte default MTU.
- The transport cases cover the per-address cap, expiry of failed attempts and the exemption for a
  full server. The traffic API's per-session, server and client counters are an explicit J107
  decision. Manifest uses the server total and the suite checks the other two against it.
