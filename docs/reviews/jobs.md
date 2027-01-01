# Review: jobs

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

The worker hand-off and I/O shutdown look sound, and both previous fixes are in place.
The priority is to make the promise about nested loops hold when the outer loop fits in one chunk.

## Findings

### 7. [bug] [medium] A serial outer loop can send a nested loop to other threads

- **Where:** `source/engine/jobs/include/jettison/jobs/WorkerPool.h:31-33,74-75` (nesting and
  `InBody`), `source/engine/jobs/src/WorkerPool.cpp:192-209,354-364` (`Run` and `ParallelFor`).
- **Now:** Only a shared pass sets the thread flag. When the outer count falls to one chunk, or the
  outer pool has no workers, the body runs with the flag clear. An inner loop can then use workers
  even though the caller was promised it could use the outer thread's own state. This contradicts
  `docs/architecture.md:405`. The nesting test at `source/engine/jobs/tests/JobsTests.cpp:624-653`
  always starts with a shared pass.
- **Better:** Scope the flag around both ways of invoking a body, restoring its previous value on
  return or throw. Keep a separate indication of a shared pass for the registry check in
  `source/engine/sim/include/jettison/sim/SimWorld.h:477-483`. Using the broader flag there would
  wrongly skip the check for a system running alone. Test both serial paths and restoration on throw.
- **Checked:** In `build/reviews/modules/jobs/probe.cpp` both outer bodies reported false and the
  inner pool made eight calls for eight items at grain one. The in-place path makes one call.
  I found no current game failure.
- **Effort:** medium, in the pool, the world's debug check and their tests.

### 8. [speed] [medium] Pool construction reads the whole CPU topology twice by default

- **Where:** `source/engine/jobs/include/jettison/jobs/WorkerPool.h:42` (default argument),
  `source/engine/jobs/src/WorkerPool.cpp:324-340,406-415` (placement and `DefaultThreads`) and
  `source/engine/sim/src/SimWorld.cpp:110-115` (`Workers`).
- **Now:** Counting cores and choosing pins each walk sysfs. The world pays for both on first use
  even with an explicit count of zero. The argument to `value_or` is evaluated in either case.
  This puts two directory scans in the first step that needs the pool.
- **Better:** Give default construction its own overload. Take one ordered core list per construction
  and use its size for the default count, retaining the hardware fallback. Skip discovery for an
  explicit zero. Have the world select the constructor by whether a count was set. Keep the list
  local since each constructing thread can have a different affinity mask.
- **Checked:** Traced `source/engine/platform/src/Cores.cpp:139-156,169-181,197-207`. Across ten
  constructions the scratch probe measured about 1,248 read calls per default pool and 624 per
  explicit zero via `/proc/self/io`. Zero alone averaged 3.4 and 8.2 ms in two debug runs.
- **Effort:** small, in pool construction and the world's lazy initialisation.

### 9. [tests] [medium] The lowest exception test can pass without replacing an earlier failure

- **Where:** `source/engine/jobs/tests/JobsTests.cpp:683-707` (lowest item) and
  `source/engine/jobs/src/WorkerPool.cpp:376-384` (`Failures::Record`).
- **Now:** Sleeping for two milliseconds at item 37 gives another thread a chance to throw first.
  If workers wake late, 37 is the only failure recorded. A pool that always keeps the first
  exception can pass. Item 38 shares 37's chunk and cannot overtake it.
- **Better:** Add a case with one worker and four items at grain one. Hold the caller at item 0
  with a bounded wait. The worker throws at 2, skips 3 and steals 1. Have 1 release the caller,
  which then throws at 0. Require the exception from 0 and fail on timeout. Keep the existing
  thread counts for recovery coverage and remove the sleep.
- **Checked:** The scratch probe forced that order 100 times. All returned the lower exception.
  The worker reaches 1 only after recording 2, by the block split and stealing order at
  `source/engine/jobs/src/WorkerPool.cpp:216-227,291-304`.
- **Effort:** small, in the jobs suite alone.

## Looked at and sound

- The clang-debug build at `-j 5` and jobs suite at `-j 4` passed through `scripts/heavy.sh`.
  All 21 cases and 1,394 assertions passed.
- The shutdown test owns its stop token. The world now owns the sole apply loop and tests order,
  caller thread and no application after failure. Manifest's trade systems use that loop.
- Checked late wakes, last-chunk contention and partial start. The caller closes admission and waits
  for admitted workers before releasing the body.
- Traced resource and renderer completions, scene and physics reads and Manifest's journal writes.
  The I/O thread joins before queue destruction. A failed item leaves later completions for the next drain.
