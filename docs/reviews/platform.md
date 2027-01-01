# Review: platform

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All six fixes from the last review hold. The most useful change is to track which crashes the player
has actually been told about. A clock change can currently cost the player a whole unseen report.

## Findings

### 15. [bug] [medium] Retention can delete a crash before the player hears of it

- **Where:** `source/engine/platform/src/Crash.cpp:1197-1222,1266-1292` (`CrashesIn`,
  `TakeNewCrashReports`) and `docs/decisions.md:2316-2319` (J210).
- **Now:** Every name sorting at or below the last name announced counts as seen. After the clock
  moves back, a new crash can sort first. With five already kept, the next start silently deletes
  both its report and its log. Two runs crashing in the same second can also arrive out of PID order.
- **Better:** Store the set of announced stems still present in the directory. Use membership for
  notification and for permission to prune. Keep the date for ordering. Read the old single filename
  as one known stem on upgrade, accepting a possible repeat warning for older files.
- **Checked:** In `build/reviews/modules/platform/check.cpp` I added a 28 December report after five
  later names had been seen. The call returned no paths and removed the file. The retention test in
  `source/engine/platform/tests/CrashTests.cpp:566-603` adds crashes in increasing hour order.
- **Effort:** small, in discovery, the marker format, its tests and the runtime guide.

### 16. [resilience] [medium] A closed stderr pipe can prevent an uncaught exception report

- **Where:** `source/engine/platform/src/Crash.cpp:983-990,1014-1032` (`OnSignal`, `OnTerminate`),
  `source/engine/core/src/Log.cpp:219-265` (`UseSinks`, `Deliver`) and
  `source/engine/render/src/vulkan/DeviceContext.cpp:69-70` (`check_vk_result`).
- **Now:** Both callers log to blocking stderr before entering the code that ignores SIGPIPE and
  arms the alarm. If a launcher stops reading and closes the pipe, the fatal line can kill the
  process before it writes the report or runs the sudden-end hooks. A full pipe can stall it there.
- **Better:** Have the direct abort path take responsibility for the fatal line. Give core a way
  to append it to the tail and file without invoking stderr or callbacks, skipping a busy log lock.
  Keep the reason in the report head regardless. Let the bounded report copy handle stderr.
- **Checked:** With SIGPIPE at its default and the pipe reader closed, an uncaught worker exception
  in the scratch child ended on signal 13 and left the report directory empty. The pipe cases in
  `source/engine/platform/tests/CrashTests.cpp:198-248` fault directly. Repeat them with an exception.
- **Effort:** medium, across platform, core logging, the renderer and child tests.

### 17. [bug] [medium] A failed restart separates the previous run's log from its report

- **Where:** `source/engine/platform/src/Crash.cpp:1234-1248,1313-1329` (`KeepLog`, `RunLog`) and
  `source/engine/core/src/FileLock.cpp:17-48` (`TryAcquire`, `HolderOf`).
- **Now:** The constructor reads the previous PID before locking. Taking the lock overwrites it
  before the old log moves. If the crash directory is unavailable, the log stays behind bearing
  the restarting process's PID. Recovery then counts one crash twice and uses two of the five places.
  Reading before locking also misses a clean exit that clears the mark between those operations.
- **Better:** Separate acquiring the lock from writing the holder. Read the old mark under the lock,
  distinguishing a read error from an empty file. Move the log before publishing the new PID.
  Keep the existing acquire-and-label operation for ordinary lock users.
- **Checked:** I seeded a mark and report for PID 123, made the crash directory unavailable, then
  restored it and retried. The mark had changed to 312. Discovery returned the 123 report and a
  separate 312 log. `source/engine/platform/tests/CrashTests.cpp:709-739` checks the log bytes
  after a failed mark write, with no previous mark or retry.
- **Effort:** medium, in core's lock API, log recovery and their tests.

### 18. [bug] [medium] Offline symbolisation can name the wrong call for a direct abort

- **Where:** `source/engine/platform/src/Crash.cpp:665,876-887,1121-1127` (`Symbolise`,
  `WriteReport`, `ReportAndAbort`) and `scripts/symbolise-crash.sh:26-29` (frame zero).
- **Now:** A direct abort supplies its caller's return address. The live symboliser subtracts one
  for that frame when given a reason. The script always treats frame zero as a stopped instruction.
  The address after a call that never returns can belong to unrelated code.
- **Better:** Pass the origin explicitly to the report writer. For a direct abort adjust frame
  zero's module offset once after unwinding, keeping the raw address intact. Both readers can then
  use the stored first offset unchanged, even for an empty reason. Leave signal frames as they are.
- **Checked:** Disassembled the debug suite. For `OnTerminate` the script on a frame fixture at
  `0x69ea8` named an exception pointer constructor inlined at line 1020. At `0x69ea7` the same
  `addr2line` named the actual abort call at line 1032. Test both readers against one direct abort.
- **Effort:** small, in the writer, live symboliser, format documentation and tests.

## Looked at and sound

- The clang-debug build at `-j 5` and platform suite at `-j 4` passed through `scripts/heavy.sh`.
  All 47 cases and 342 assertions passed.
- Checked the full-disk fallback, shared number writer, missing build ID lookup and both directory
  scan fixes. A failed discovery scan leaves the marker alone. The watcher rebuilds after overflow.
- The CPU and environment test seams are private. Checked XDG resolution against the shell and
  Manifest's host and server, and worker placement against the settled per-processor topology rule.
