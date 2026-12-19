# Review: net

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The earlier fixes hold and the loopback suite covers the main session and snapshot paths well.
The first change to make is to seal simulated inputs when they leave the delay line. Otherwise
an acknowledgement can overtake an input and the server closes a healthy connection.

## Findings

### 8. [bug] [medium] A snapshot can disconnect a client sending inputs under simulated latency

**Fixed 2026-12-20.**

- **Where:** `source/engine/net/src/Client.cpp:129-135,300-304,473-485` (`SendHeld`, `View`, `Send`),
  `source/engine/net/src/Seal.cpp:167` (`Open`) and `source/engine/net/src/Server.cpp:248-249` (`Take`).
- **Now:** The client seals an unreliable input before holding it. A snapshot acknowledgement goes
  straight out on the same channel with a later counter. When the input leaves the delay line,
  the server has already opened the acknowledgement and closes the session as `BadMessage`.
  The simulated exchange in `source/engine/net/tests/NetTests.cpp:456-563` sends no snapshots.
- **Better:** Check the size and kind at enqueue time, hold the kind and owned body, then build
  and seal the packet in `SendHeld`. Keep acknowledgements immediate. `DelayLine::Receive` already
  discards overtaken inputs. Correct the account in `docs/networking.md:247-254` and test that
  an input held across an acknowledgement arrives with the session still open.
- **Checked:** `build/reviews/modules/net/timing.cpp` queued one input with 100 ms latency, no
  jitter or loss, then sent one snapshot. The server counted two unreliable packets and reported
  `BadMessage`. Manifest sends its client requests reliably in
  `../manifest/source/game/remote/src/Client.cpp:143-165`.
- **Effort:** medium, in the client's outgoing delay lines, loopback suite and networking guide.

### 9. [bug] [medium] A blocking server poll can admit a hello after the handshake deadline

**Fixed 2026-12-20.**

- **Where:** `source/engine/net/src/Server.cpp:383-401` (`Server::Poll`) and
  `docs/networking.md:187` (`handshakeTimeout`).
- **Now:** The server expires pending sessions once before waiting. It passes the entire wait to
  ENet and handles a hello that wakes it without checking the time again. The next poll skips the
  now admitted session. The same stale time can keep an address barred after its window expires.
- **Better:** Cap the wait at the earliest pending deadline. Check expiry again on waking, before
  dispatching a pending peer's packet, and age the connecting address's refusals before `Barred`.
  Test a delayed hello across a blocking poll and require `HandshakeTimeout` without a verifier call.
- **Checked:** In `build/reviews/modules/net/timing.cpp` the server sent its offer with a 150 ms
  handshake limit, then polled for up to 500 ms. The client waited 250 ms to answer. That poll
  admitted it. Manifest normally waits only 10 ms (`../manifest/source/apps/manifest/main.cpp:67,378`).
- **Effort:** small, in the server poll loop and timing tests.

### 10. [docs] [medium] The networking guide's server example no longer compiles

**Fixed 2026-12-20.**

- **Where:** `docs/networking.md:317-329` (race verifier) and
  `source/engine/net/include/jettison/net/Server.h:79` (`Verifier`).
- **Now:** The example returns a bool. The server now takes a callable returning an optional
  scoped reason, so a developer following the example cannot construct the server.
- **Better:** Use the consumer's explicit `-> std::optional<Net::Reason>` return type, return
  `std::nullopt` on success and `Net::Reason::BadCredential` on a miss.
- **Checked:** Compared the example with `source/test/consumer/main.cpp:240-252` and
  `../manifest/source/game/remote/src/Server.cpp:274-295` (`Verify`). Both use the current contract.
- **Effort:** small, confined to the guide.

## Looked at and sound

- The clang-debug build and net suite passed through `scripts/heavy.sh` with CTest at `-j 24` (3.60 s).
- The server falls back to a whole view when a delta exceeds the limit. The suite covers the
  exact fit, baseline eviction, declined views and a view closing another session.
- Repeated disconnects preserve the queued close. Both ends time out a silent admitted peer.
  Manifest refuses a fourth session before recording it. The wire and seal use core's byte helpers.
