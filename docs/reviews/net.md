# Review: net

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All three earlier fixes hold. The first change to make is to stop asking the game for records as
soon as it closes a session. The game can already have discarded the viewer's state by the next call.

## Findings

### 11. [bug] [medium] Record encoding continues after the viewer disconnects

- **Where:** `source/engine/net/src/Server.cpp:512-525` (`SendRecords`) and
  `source/engine/net/src/RecordQueue.cpp:163-169` (`Next`).
- **Now:** The server checks the session after listing things and after encoding the entire update.
  Moving the queue out keeps it alive, but if the first body callback disconnects the viewer and
  removes its actor, the next callback can fail looking up that actor. The update is discarded anyway.
- **Better:** Let the private encoder return an empty optional to cancel the update. Check the
  session after each game callback and stop `Next` on cancellation. Keep an empty byte vector valid
  and keep departure records separate. The public callback need not change.
- **Checked:** In `build/reviews/modules/net/probe.cpp` the first callback disconnected the session.
  All three listed records still reached the callback. Give the second viewer in
  `source/engine/net/tests/NetTests.cpp:1021-1045` three records and keep the one-call assertion.
- **Effort:** small, in the server, private queue and loopback test.

### 12. [bug] [medium] A course can start turning abruptly while reporting zero spin

- **Where:** `source/engine/net/src/Course.cpp:67-91` (`Course::Take` and `At`) and
  `source/engine/net/include/jettison/net/Course.h:16-24` (`Motion::spin` and the continuity promise).
- **Now:** The correction rotates the carried orientation, but the code adds the derivative of
  its rotation vector directly to the carried spin. When the axes differ, the correction also
  rotates that spin, and the vector derivative is itself in different coordinates. The displayed
  angular velocity jumps on receipt. A further correction starts from the wrong speed.
- **Better:** For correction rotation R with rotation vector r, compute displayed spin as
  R times carried spin plus the SO(3) left Jacobian at r times the vector derivative. In `Take`,
  solve that same equation for the initial derivative using the previous displayed spin. Use the
  small-angle limits near zero. Test successive corrections about different axes.
- **Checked:** The probe started at rest, then took a 90-degree turn about Z with spin 1 rad/s
  about X. Over the next 100 ns the relative quaternion gave (-0.637, -0.363, 0) rad/s while
  `At` reported zero at receipt. `source/engine/net/tests/RecordTests.cpp:488-503` checks orientation
  at receipt and differentiates position alone. Manifest plans to use this for nearby ships in L135.
- **Effort:** medium, in course maths and its tests.

### 13. [bug] [medium] Simulated clients accept reliable sends after disconnect

- **Where:** `source/engine/net/src/Client.cpp:507-519,529-538` (`Send` and `Disconnect`) and
  `../manifest/source/game/remote/src/Client.cpp:144-167` (`Submit` and `Retry`).
- **Now:** Disconnect drains the outgoing lines and starts closing the peer. The client stays
  admitted until the close event. A new send on a simulated line returns true even though the
  peer can no longer take it. Manifest uses success to record an unanswered request and advance
  the command sequence.
- **Better:** Require a connected peer in the common send check before either path. Keep polling
  for the close event and preserve messages queued before disconnect. Exercise both modes in
  `source/engine/net/tests/NetTests.cpp:1080-1098` with a second send after the first disconnect.
- **Checked:** The loopback probe called `Send` immediately after `Disconnect`. It returned false
  normally and true with 100 ms simulated latency. ENet checks the peer state in
  `build/clang-debug/_deps/enet-src/peer.c:113`. No Manifest session was run.
- **Effort:** small, in the client and loopback test.

### 14. [tests] [medium] The thousand-thing test can miss stale contacts for most of the run

- **Where:** `source/engine/net/tests/RecordTests.cpp:525-574` (the lossy link and freshness checks).
- **Now:** Outside seconds 16 to 20 the size check compares the map with itself. Only three IDs
  have their age checked. A distant contact can arrive once and remain stale for the entire minute.
  Counting bytes in the encoder also counts the first record that did not fit, as
  `source/engine/net/src/RecordQueue.cpp:168-189` encodes before checking the remaining space.
- **Better:** Check the expected IDs after joining, allowing time for departure and return of ID 5.
  Track the age of the distant class over several 15-second periods with a loss allowance. Count
  delivered body bytes from the decoded updates for the near and far comparison.
- **Checked:** Traced the seeded link and the final count. Neither checks a second delivery for
  ID 900. As a regression check, suppress its updates after the first and require the test to fail.
- **Effort:** small, confined to the records suite.

## Looked at and sound

- The clang-debug build at `-j 5` and net suite at `-j 4` passed through `scripts/heavy.sh` (5.80 s).
- Held messages are sealed on dispatch. Simulated loss precedes acknowledgement. Blocking server
  polls cap the wait and check expiry before handling an event. The guide uses the optional verifier.
- Checked whole-view fallback after baseline eviction, receipts spanning 64 updates, retransmission
  after a quiet spell and a thing returning before its departure is acknowledged.
