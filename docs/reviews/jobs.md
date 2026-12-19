# Review: jobs

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The pool's hand-off and the I/O worker's shutdown order look sound under their callers' contracts.
Fix the shutdown test first. It can destroy the stop token while the worker is still about to use it.

## Findings

### 5. [tests] [medium] The shutdown test can destroy the stop token before callback registration

**Fixed 2026-12-20.**

- **Where:** `source/engine/jobs/tests/JobsTests.cpp:241-265` (destruction finishes the current item),
  `source/engine/jobs/src/IoWorker.cpp:43-44,96-102` (`State::thread`, destructor and `Stopping`).
- **Now:** The first item captures `stopping` by reference and increments `started` before constructing
  its stop callback. The test thread can see that increment and leave the block immediately. It destroys
  the token before the worker, so callback registration can race with destruction or read a dead token.
  The join comes too late to protect that reference.
- **Better:** Capture the token by value with `[&, stopping]`. The item then owns a token even if the
  stop request arrives first. Registration in that case releases the semaphore immediately. Keep the
  counter and semaphore outside the worker's scope as they are.
- **Checked:** Read the code assuming pre-emption after line 253. The wait at line 260 only
  establishes that the increment ran. The suite passed and did not expose the race.
- **Effort:** small, one capture in the test.

### 6. [dry] [medium] The jobs tests check a second apply loop that no game code calls

**Fixed 2026-12-20.**

- **Where:** `source/engine/jobs/include/jettison/jobs/WorkerPool.h:69-73,144-151` and
  `source/engine/sim/include/jettison/sim/SimWorld.h:437-455` (both `ComputeThenApply` templates),
  `source/engine/jobs/tests/JobsTests.cpp:645-722` (ordered results and exceptions).
- **Now:** Both call `ComputeInOrder` and move each result to the callback in index order. The world
  needs to check registry sizes between those steps. It runs its own loop, so the jobs tests for
  caller thread, index order and zero applications on failure can pass if the world's loop breaks.
- **Better:** Drop the pool's `ComputeThenApply` and point the world header at `ComputeInOrder`.
  Keep the uneven result and lowest exception checks in jobs against that primitive. Put the callback
  checks on `SimWorld::ComputeThenApply` beside the sum test in `source/engine/sim/tests/SimTests.cpp:1034`.
  Include a failing computation and check that no callback ran.
- **Checked:** Ran `rg 'ComputeThenApply|ComputeInOrder'` across both source trees and open cards.
  Only `JobsTests.cpp:668,698` calls the pool version. Manifest's `source/game/trade/src/Trade.cpp:1472,1957`
  calls the world version. No open card needs the pool overload.
- **Effort:** small, one public template, the world header and both suites.

## Looked at and sound

- The clang-debug build and `ctest --test-dir build/clang-debug -j 24 -R '^jobs$' --output-on-failure`
  passed through `scripts/heavy.sh`. All 21 cases and 1,467 assertions passed.
- Traced late wakes, stealing the last chunk, partial thread start and exception recovery. Closing the
  gate prevents new admissions and the caller waits for admitted workers before releasing the body.
- The I/O thread joins before its queues go away. A drain counts finished items before callbacks run,
  and a throw leaves later completions queued. Resource loads and renderer reads retain their results
  through completion. The shell releases the resource manager before joining the worker.
