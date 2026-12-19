# Review: platform

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The previous fixes hold, including recovery from a lost watch queue and a stalled stderr reader.
The most useful change is to keep crash diagnostics available when the report opens but the disk
cannot take the writes.

## Findings

### 9. [resilience] [medium] A full disk can silence both copies of a crash report

**Fixed 2026-12-20.**

- **Where:** `source/engine/platform/src/Crash.cpp:235-241,745-750,827-862` (`Writer::Flush` and
  `WriteReport`), `source/engine/core/src/Descriptor.cpp:56-68` (`WriteAll`).
- **Now:** Opening the file switches off direct output to stderr. If the first write fails,
  `WriteAll` stops silently. The handler ignores the flush error too and copies the empty file
  to stderr. The player loses even the signal and instruction address.
- **Better:** Return success from `WriteAll`. On a failed head write, send the buffered head and
  subsequent frames through the bounded stderr writer. Keep the tail file-only. If a later write
  or `fsync` fails, warn on stderr that the file is incomplete. Keep file-first ordering on success.
- **Checked:** In `build/reviews/modules/platform/review.cpp` I made writes to the open report
  fail with ENOSPC and disabled symbolisation. SIGABRT survived, with zero bytes in both outputs.
- **Effort:** medium, in the handler, core descriptor and log-tail writers, and child tests.

### 10. [resilience] [medium] Scanning old crash reports can stop the next start

**Fixed 2026-12-20.**

- **Where:** `source/engine/platform/src/Crash.cpp:1039-1066` (`TakeNewCrashReports`) and
  `source/engine/app/src/Application.cpp:1220-1235` (`InitUser`).
- **Now:** The iterator takes an error code at construction, but the range loop advances it with
  the throwing overload. A read failure escapes the shell's catch for installation. Conversely,
  an entry status error silently skips a report and a later name can mark it seen for good.
- **Better:** Check construction, each status and each explicit `increment(error)`. Keep a missing
  directory quiet. On other failures warn with the path and return without advancing the marker.
- **Checked:** The scratch probe returned EIO from `readdir` after one entry. The call threw
  “directory iterator cannot advance”. The suite's discovery test covers complete scans only.
- **Effort:** small, in discovery and its tests. The suite already injects a mid-scan error in
  `source/engine/platform/tests/CoresTests.cpp:34-58`.

### 11. [bug] [medium] A partial directory scan leaves the cook silently missing edits

**Fixed 2026-12-20.**

- **Where:** `source/engine/platform/src/DirectoryWatcher.cpp:68-87,107-115` (`Watch`, `Restart`)
  and `source/tools/cook/Watch.cpp:62-69` (`WatchTree`).
- **Now:** A listing error ends the loop as if the scan finished. The parent watch cannot see
  writes inside an existing child that the scan missed. Even if the first cook reads the whole
  tree successfully, later saves there leave the output stale.
- **Better:** Check the iterator and entry errors before another operation can clear them. Keep
  tolerating vanished descendants. Throw with the directory and error on other failures so the
  cook cannot announce a complete watch. Test the initial scan and a directory moved in.
- **Checked:** Injected EIO on the first directory read with an existing `tree/deep`. Construction
  succeeded and a closed write to `tree/deep/edit` returned zero events in a 100 ms wait.
- **Effort:** small, in the watcher and tests. Share the directory read failure fixture with 10.

### 12. [bug] [medium] One missing build ID stops offline symbolisation of the remaining stack

**Fixed 2026-12-20.**

- **Where:** `source/engine/platform/src/Crash.cpp:633-649,819-825` (`WriteBuildId`, `WriteReport`)
  and `scripts/symbolise-crash.sh:16-17,30-37` (debug file lookup).
- **Now:** A module without a mapped build ID gets a path alone. With a build directory supplied,
  the grep for its ID finds nothing. Under `pipefail` the assignment fails and `errexit` ends the
  script before its filename fallback or any later frame.
- **Better:** Use a lookup that succeeds with empty output for an absent ID, for example an awk
  literal prefix match. Keep read errors fatal. Test an untagged library before a tagged frame.
- **Checked:** Ran the script with `build/reviews/modules/platform/no-id.txt` and its directory.
  With the first ID absent and the second present it exited 1 without printing either frame.
- **Effort:** small, in the script and a report fixture.

### 13. [yagni] [medium] The SDK exposes CPU and environment test seams

**Fixed 2026-12-20.**

- **Where:** `source/engine/platform/include/jettison/platform/Cpu.h:17-28` (`CpuFeatures`,
  `DetectCpuFeatures`) and `source/engine/platform/include/jettison/platform/Paths.h:24,39-49`
  (`EnvironmentLookup` and the overloads taking it).
- **Now:** The guard needs feature detection internally. Only tests ask for the result directly
  or supply environment lookups. Publishing these commits the SDK to the guard's feature list
  and a second way of calling each path resolver.
- **Better:** Move the CPU declarations into `src/CpuBaseline.h` and the injected overloads into
  a private header shared with the path tests. Keep the link guard and both process resolvers.
- **Checked:** Searched both source trees and open cards with
  `rg 'CpuFeatures|EnvironmentLookup|ResolvePaths?\(|platform/Cpu.h'`. Outside platform the shell
  uses the process overload, as do Manifest's server and host. No open card needs the seams.
- **Effort:** small, in platform headers, includes, CMake and the runtime document.

### 14. [dry] [medium] The crash handler formats the same numbers twice

**Fixed 2026-12-20.**

- **Where:** `source/engine/platform/src/Crash.cpp:205-231,271-285,585-600,674-680`
  (`Writer::Decimal`, `Writer::Hex`, `Builder::Decimal`, `Symbolise` and `WriteBuildId`).
- **Now:** Both outputs carry identical decimal conversion and padding. The symboliser builds
  hexadecimal addresses separately from the raw report. Three places spell the hex alphabet.
- **Better:** Follow `WriteTime` and share fixed-buffer decimal and hex emitters taking an output
  with `Text`. Keep the return-address adjustment in `Symbolise` and use one hex alphabet for
  addresses and build IDs. This keeps allocation and locale handling out of the signal path.
- **Checked:** Compared both decimal loops and both address loops. The argument needs the same
  prefix and minimum width as an unpadded report offset. Build IDs need two digits per byte.
- **Effort:** small, confined to the crash writer and its output tests.

## Looked at and sound

- The clang-debug build and platform suite passed through `scripts/heavy.sh` with CTest at
  `-j 24`. All 37 cases and 218 assertions passed.
- The handler preserves the log tail on a damaged stack, keeps named frames in call order and
  survives a closed or full stderr pipe. The shell catches a refused crash directory.
- Overflow replaces the inotify queue. The cook accepts the root as a change, and moving the
  root raises an error. Nested links stay outside the recursive watch.
- Checked the guard's baseline flags, the shared rejection path, XDG fallbacks and worker placement
  against the affinity mask. The topology reader follows the settled per-processor rule.
