# Review: sim

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The service commit fix holds, and the save and fast-forward tests compare complete states.
The first change to make is to keep input queued for the next step across a prediction rewind.
Otherwise a player can send a control to the server and lose it locally before it takes effect.

## Findings

### 2. [bug] [high] Rewinding prediction loses commands waiting for the next step

**Fixed 2026-12-20.**

- **Where:** `source/engine/sim/src/Predictor.cpp:26-52` (`Predictor::Correct`),
  `source/engine/sim/src/SimWorld.cpp:474-482` (`Load`) and
  `../manifest/source/apps/client/src/Prediction.cpp:111,117-124,142-150` (`Take`, `Seconds`, `Steer`).
- **Now:** A frame can queue flight controls and run zero steps. If a correction arrives before
  the next step, loading the old save replaces the live queue. The replay ends with the last
  completed step, so no history entry holds the waiting controls. The client keeps flying on
  the previous input until another command or correction changes it.
- **Better:** Keep the present queue aside across the load and restore it after replay, in order,
  before accepting further input. Preserve it on load refusal too. In the predictor fixture,
  queue two marks after the last step, correct twice, then step once and check the trail and hash
  against a world that received the same input without rewinding.
- **Checked:** Built `build/reviews/modules/sim/probe.cpp` against the debug libraries. After one
  step I queued `Mark{3}` and corrected step 0. The queue was empty and the next step left trail 0.
  The ground test queues controls after correction and steps immediately
  (`source/samples/ground/tests/GroundTests.cpp:624-648`). I did not run the graphical client.
- **Effort:** small, in the predictor and its suite.

### 3. [bug] [medium] Retrying a refused prediction can advance the clock twice on replay

**Fixed 2026-12-20.**

- **Where:** `source/engine/sim/src/Predictor.cpp:17-22,37-52` (`Step`, `Correct`) and
  `source/engine/sim/src/SimWorld.cpp:254-262` (`SimWorld::Step`).
- **Now:** The predictor appends history and may evict the oldest save before the world checks
  command handlers. A missing handler leaves the world unchanged. Register it and retry, and two
  entries now name the same step. The check on the last entry passes, but replay runs both.
- **Better:** Keep the append before stepping so it can allocate safely. Pop the new entry and
  rethrow if stepping fails. Evict the oldest only after success. Test a refusal with a full
  window, then a retry and a correction, checking both the replay count and the clock.
- **Checked:** In the same probe, step 1 refused a reflected command with no handler. After
  registration and retry the clock read 2. Correcting step 1 ran two steps and left it at 3.
- **Effort:** small, in the predictor and its suite.

### 4. [bug] [medium] A prediction snap leaves events from the superseded state in the queue

**Fixed 2026-12-20.**

- **Where:** `source/engine/sim/src/Predictor.cpp:29-33` (`Correct`),
  `source/engine/sim/include/jettison/sim/Predictor.h:37-42` and `docs/simulation.md:277-280`.
- **Now:** A rewind drops pending events through the load. A snap calls the correction directly,
  so presentation can still play a sound or show a notification for the state just replaced.
  Both public descriptions promise to drop pending events on correction.
- **Better:** Take and discard the old events before calling `truth` on the snap path. Test a
  current-step snap and one older than the window. Emit a distinct event inside the callback
  and check that only that event survives.
- **Checked:** The probe queued one event and corrected at the current step. One event remained.
  The snap cases in `source/engine/sim/tests/PredictorTests.cpp:153-177` check movement and time.
- **Effort:** small, in the snap branch and predictor tests.

### 5. [tests] [medium] The entity order test passes if InEntityOrder skips sorting

**Fixed 2026-12-20.**

- **Where:** `source/engine/sim/tests/SimTests.cpp:989-1010` (the order test) and
  `source/engine/sim/include/jettison/sim/Order.h:21-26` (`InEntityOrder`).
- **Now:** The fixture inserts components backwards. EnTT walks those storages backwards again,
  so both views already yield the expected order. The separate reversed vector tests the sorter
  alone. Losing the call from the view helper would let storage history decide simulation order.
- **Better:** Insert in a mixed order such as 2, 0, 4, 1, 3, still omitting velocity on 2.
  Check both results against the same expected lists. Repeat after removing and reinserting
  a component to cover a different packed order for the same entities.
- **Checked:** Repeated the fixture with the predictor's component types in the probe. The raw
  views gave 0, 1, 2, 3, 4 and 0, 1, 3, 4 before any sort.
- **Effort:** small, confined to the simulation suite.

## Looked at and sound

- The clang-debug build and `ctest -j 24 -R '^sim$' --output-on-failure` passed through
  `scripts/heavy.sh`. The scratch probe used the same wrapper.
- Service preparation is const and commit is noexcept. The long string moves into place and
  refusal by a second service leaves both live values alone.
- Replayed saves keep the generator, entity generations and queued commands. Quiet skips match
  ordinary stepping byte for byte at each alarm boundary.
- Snapshot refresh checks the full entity identifier. Recycled slots, changes of frame and
  reuse across worlds are covered. Definition replacement keeps the old set on refusal.
