# Review: platform

Reviewed at `09e287c9`, 2026-12-10, by Sol at high effort.

Paths and the CPU guard work through their normal entry points, and the crash handler now saves the
head and log tail before unwinding. The most valuable remaining change is to make stderr independent
of the crash file, so losing the log reader cannot cut the report short.

## Findings

### 8. [resilience] [high] A closed stderr pipe cuts the crash report short and replaces its signal

**Fixed 2026-12-10.**

- **Where:** `source/engine/platform/src/Crash.cpp:122-133` (`WriteAll`), `:205-219`
  (`Writer::Flush` and `Echo`), `:730-763` (`WriteReport`) and `:849-854` (`OnSignal`).
- **Now:** When a game's stderr is piped to a log reader that has exited, echoing the head raises
  SIGPIPE before the handler writes the log tail or walks the stack. The crash file stops at the
  instruction address, and the process dies by SIGPIPE instead of re-raising the original signal.
  This breaks the crash status promised by `docs/runtime.md:252-253`.
- **Better:** Write the file's head, tail and raw frames before mirroring the head and frames to
  stderr. Ignore SIGPIPE once the reporting thread owns the crash, so a lost pipe becomes an output
  error. Keep stderr as the fallback when the file cannot be opened. In the child test, close the
  pipe's reader after logging and check the tail, the raw frames and the original signal.
- **Checked:** `build/reviews/modules/platform/review_recovery.cpp` logged a line, redirected stderr
  to a pipe whose reader had closed, then raised SIGABRT. The child died by SIGPIPE and the file
  contained the head alone.
- **Effort:** small, in the writer, signal handler and crash tests.

### 5. [bug] [medium] The watcher keeps reporting directories that have left the source tree

**Fixed 2026-12-10.**

- **Where:** `source/engine/platform/src/DirectoryWatcher.cpp:23-24` (`kEvents`), `:111-136`
  (`State::Take`) and `:179-185` (`Wait`); `source/tools/cook/Watch.cpp:35-39` and `:62-83`.
- **Now:** After overflow, rescanning adds watches to the existing set. A directory moved out while
  its departure was lost still reports under its old name. Replacing the watched root also leaves
  the old inode watched, with edits in the replacement ignored. The cook can stay idle on new
  assets, or cook in response to edits in the displaced tree. It also filters out the root event
  as hidden, though an overflow can leave only the root to signal that a visible file was deleted.
- **Better:** On overflow, discard the rest of the old queue, start a fresh inotify instance and
  rescan. Make the root event request a full cook even when the rescan finds an empty tree. Request
  root move and delete events and report a lost root with an error naming the path, so the cook
  can stop and say why. Test both overflow and replacement.
- **Checked:** Rebuilt `build/reviews/modules/platform/watch_probe.cpp`. With a queue of 16,384,
  the rescan found a new directory but still reported edits from one moved out, at its old path.
  `review_recovery.cpp` replaced the root and saw zero events for the replacement and two for an
  edit under the old root, both reported as paths under the replacement. Read the cook's root filter
  against `source/tools/cook/CookTree.cpp:1518-1522` (`IsHidden`).
- **Effort:** medium, in the watcher, its contract and tests, and the cook's change filter.

### 3. [resilience] [medium] A crash directory that cannot be made stops the game at start-up

**Fixed 2026-12-10.** The shell warns and plays on with no handler, the record's smaller choice; the strict installation stays for the callers that need it, as Manifest's server.

- **Where:** `source/engine/platform/src/Crash.cpp:884-893` (`InstallCrashHandler`),
  `source/engine/app/src/Application.cpp:1234-1256` (`InitUser`) and
  `source/engine/platform/tests/CrashTests.cpp:316-320`.
- **Now:** The shell catches a failure to create the state directory so it can play on, then
  installs the crash handler on a child of that directory. Installation throws for the same failure
  and ends the run. The handler already has a stderr path when a report file cannot be opened.
- **Better:** Decide whether the shell should use an explicit best-effort installation that warns
  and reports to stderr when crash storage is unavailable, or warn and continue with no handler.
  The strict installation contract has a test and can still serve callers that need it. Manifest's
  server makes its crash directory before installing at `../manifest/source/apps/manifest/main.cpp:321-328`.
- **Checked:** The refusal test passed. With writable data and config directories beside a read-only
  state directory, `render_test --offscreen --user-dir` exited 1 while making `state/crashes`.
- **Effort:** small for a catch in the shell, or medium for a stderr-only installation and its tests.

### 4. [simplify] [medium] Topology discovery checks relationships the worker pool never uses

**Fixed 2026-12-10.** Linux's lists agree by construction, and disagree only while a processor goes
offline, whose pin is refused anyway; every cross-check held on this machine. They are gone, a
processor's core and last-level cache read from its own files, and the four seams are in
`src/Processors.h` ([decisions](../decisions.md), "Topology is read as the kernel writes it").

- **Where:** `source/engine/platform/src/Cores.cpp:135-298` (`Agree`, `Caches`, `LastLevel` and
  `ReadProcessors`) and `source/engine/platform/tests/CoresTests.cpp:28-62` and `:182-405`.
- **Now:** The pool needs a sibling group and a last-level cache group per allowed processor. The
  reader also compares every instruction and lower-level cache across processors and siblings.
  A disagreement disables placement altogether. The extra rules take most of the reader and
  about half its suite, including a replacement for libc's `readdir`. Placement and the default
  worker count are the only uses (`source/engine/jobs/src/WorkerPool.cpp:310-327` and `:378-387`).
- **Better:** Keep validating the fields used to identify siblings and select the highest data or
  unified cache. Compare, at most, the groups used for placement and let unreadable required
  fields fall back as today. Move `Processor`, `OrderCores`, `LowestInList` and `ReadProcessors`
  from the public header to a private header for the tests. Keep the placement policy in
  `docs/decisions.md:1076-1090`. Dropping the checks would take back choices made in the J75 reviews.
- **Checked:** Read the discovery and placement together. Jettison and Manifest have no production
  calls to the four test seams. The pool takes pin targets only from the affinity mask and tolerates
  refused pins at `source/engine/jobs/src/WorkerPool.cpp:216-222`.
- **Effort:** medium, in topology discovery, the platform header and its tests.

### 2. [bug] [medium] The named frames break the order of the call stack

**Fixed 2026-12-10.**

- **Where:** `source/engine/platform/src/Crash.cpp:555-586` (`Symbolise`) and `:813-821`
  (`WriteReport`).
- **Now:** Each child gets all the frames in one module. Its output carries an adjusted address but
  no frame number. A stack that crosses from the executable to libc and back is printed out of
  order, so identifying the chain of calls means matching the addresses to the raw list.
- **Better:** Keep symbolisation in a child after the raw report. Pass each consecutive run of
  frames from one module to the symboliser and label it with its frame numbers. Check startup cost
  before changing the default tool, since GNU addr2line reparses debug data on each launch.
- **Checked:** `build/reviews/modules/platform/named-report.txt` names raw frames in order
  #00, #01, #04, #02, #03. `scripts/symbolise-crash.sh:26-45` already prints frame numbers in order
  in the offline path.
- **Effort:** small, in the symboliser loop and a test crossing a shared-library boundary.

### 6. [structure] [medium] The suite tests a copy of the CPU guard and the crash API carries unused teardown

**Fixed 2026-12-10.** `UninstallCrashHandler` went in `176a1d18`; the CPU guard's copy goes here.

- **Where:** `source/engine/platform/src/Cpu.cpp:35-52` and `:74-94` (`GuardCpuBaseline` and
  `CheckCpuBaseline`), and `source/engine/platform/src/Crash.cpp:1015-1025`
  (`UninstallCrashHandler`).
- **Now:** The CPU tests assert the rejection text from the string-building copy of the guard.
  They can pass even when the early-start path formats or reports missing features incorrectly.
  The crash uninstall function and its saved signal and terminate state have no callers.
- **Better:** Give the guard a private helper taking `CpuFeatures` and an output descriptor and
  returning whether the baseline is met. Test that helper with a pipe and keep its early-start rules
  around calls into other translation units. Remove the diagnostic copies and unused crash teardown.
- **Checked:** Read `source/engine/platform/tests/CpuTests.cpp:16-58` and the actual preinit path.
  Jettison and Manifest use neither diagnostic CPU entry point nor `UninstallCrashHandler`.
- **Effort:** small, in the CPU implementation and tests, crash install and public headers.

### 7. [docs] [medium] The runtime limits still list implemented crash diagnostics as open work

**Fixed 2026-12-10.**

- **Where:** `docs/runtime.md:481-482` and `:500`, `docs/decisions.md:1103-1106`,
  `docs/architecture.md:198-199` and `source/engine/platform/include/jettison/platform/Crash.h:35-36`.
- **Now:** The limits and ledger place build IDs in future work, and the limits leave out the
  worker stacks described earlier in the runtime document. A reader cannot tell which crash data
  is available today. The module table omits `Cores.h`, the graph omits physics' platform dependency
  and the crash header names ASan where the same contract also covers TSan.
- **Better:** Keep upload and possible minidumps as open work. Say which threads have crash stacks
  and that reports carry build IDs. Include `Cores.h`, the missing graph edge and both sanitisers.
- **Checked:** The report includes executable and libc build IDs. Read
  `source/engine/platform/src/Crash.cpp:48-58` and `:954-973`,
  `source/engine/physics/src/PhysicsWorld.cpp:777`, and `source/engine/physics/CMakeLists.txt:8`.
- **Effort:** small, in the runtime document, decision ledger, module graph and crash header.

## Looked at and sound

- The locked `clang-debug` build passed. The locked platform suite passed 30 cases and 196 assertions
  in 2.01 s.
- The previous unwinding and mapping finding is fixed. A damaged frame left the head and tail with
  zero frames. A short file mapping left both and five frames. A main-thread stack overflow left
  both and 61 frames. Raw frames and the log tail are flushed before the symboliser starts.
- The linked tests carry `JettisonCpuGuard` in `.preinit_array`. The active CPU compilation uses the
  baseline flags. Core ordering keeps its choices inside the affinity mask and preserves the caller's
  core at the front.
- Checked XDG fallbacks and single-directory lookups against the shell and Manifest consumers.
  The ordinary recursive watch tests cover atomic editor saves, directory moves and nested symlinks.
  The log-tail race affecting crash reports is tracked in `docs/reviews/core.md` finding 4.
