# Review: core

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All three fixes from the last review are in place. The most useful change is to give durable files
and crash reports the same rule for completing a write, including what to do when it makes no progress.

## Findings

### 10. [dry] [medium] The two whole-write loops disagree on zero progress

- **Where:** `source/engine/core/src/Descriptor.cpp:56-68` (`WriteAll`) and
  `source/engine/core/src/File.cpp:315-324` (`WriteDurably`).
- **Now:** Both retry an interrupted write and advance past a short one. On a zero return with
  bytes left, the descriptor helper fails but the durable writer repeats the same call indefinitely.
  The fault tests exercise a different loop from the one the crash handler uses.
- **Better:** Put the loop in one private function taking the write operation. Pass `::write` for
  the signal-safe path and `systemCalls.write` for files. Return the error number, using `EIO` for
  zero progress. Keep the public boolean result and the durable writer's path and cleanup.
- **Checked:** Traced both loops and `source/engine/core/tests/FileTests.cpp:111-130,476-489`.
  No zero return observed on disk. Inject zero once followed by success and require immediate failure
  with the old file intact. The separate stderr loop in `source/engine/platform/src/Crash.cpp:176-202`
  needs its bounded wait.
- **Effort:** small, confined to core and its fault tests.

### 11. [dry] [medium] Log levels have three independent lists of spellings

- **Where:** `source/engine/core/src/Log.cpp:34-63,376-395` (`SeverityName`, parsing and display),
  `source/engine/core/include/jettison/core/Log.h:89` (`kSeverityNames`) and
  `source/engine/app/src/TellCommands.cpp:51-58` (`RegisterToldTypes`).
- **Now:** Parsing walks the enum through spdlog and back to text. Help and the JSON returned by
  `console.log` each repeat the names. A new level can reach the file yet be absent from JSON.
- **Better:** Give core one constexpr list of severity values and literal names. Use it for parsing,
  display and the help list. Expand the same entries at compile time for the shell's enum registration.
  Keep conversion to spdlog private to the sinks.
- **Checked:** Searched both trees for the names and registrations. The lists agree today.
  `source/engine/core/tests/LogTests.cpp:135` counts six parsed entries but cannot detect a duplicate
  replacing another name or a missing registration. Check each level through parsing and JSON.
- **Effort:** medium, in core, the shell and their tests.

### 12. [yagni] [medium] Only tests use the second way to read the crash tail

- **Where:** `source/engine/core/include/jettison/core/Log.h:150-157` and
  `source/engine/core/src/Log.cpp:469-484` (`LogTail` and `WriteLogTail`).
- **Now:** The public string reader allocates a scratch string and copies the result again.
  The suite uses it as the expected result for the descriptor reader, but both call `Tail::Read`.
  A shared mistake in which lines survive can pass that comparison.
- **Better:** Keep `WriteLogTail` and capture its output in a test file. Compare against a known
  suffix of the file sink after logging more than a ring of lines. Use that capture for the
  full-disk checks too. Keep the blocked pipe test for concurrent logging.
- **Checked:** `rg -n '\bLogTail\b' source ../manifest/source` finds calls only in
  `source/engine/core/tests/LogTests.cpp:198,211,336,344,355`. Neither open queue asks for the
  string reader. `source/engine/platform/src/Crash.cpp:848` uses the descriptor.
- **Effort:** small, in core logging and its tests.

### 13. [docs] [medium] The settings contract rules out four supported switch values

- **Where:** `source/engine/core/include/jettison/core/Config.h:47-48` (`Config::GetBool`) and
  `docs/runtime.md:137-139` (configuration).
- **Now:** Both promise only `true` and `false`. A player setting `off` or `0` actually disables a
  feature even when the documented fallback would enable it.
- **Better:** Refer to `ParseSwitch` in both places. Test all six spellings through `GetBool` after
  loading YAML, keeping the existing refusal of `yes`.
- **Checked:** Commit `eb9e06fb` explicitly adopts all six. Traced `source/engine/core/src/Config.cpp:198-200`
  to `source/engine/core/src/Text.cpp:31-38`, and checked the defaults in
  `source/engine/app/src/DisplayControl.cpp:349-350` and the reader in
  `../manifest/source/apps/client/src/HelmSettings.cpp:94-96`.
- **Effort:** small, in the header, runtime guide and configuration tests.

## Looked at and sound

- Settings load the whole file before parsing and commit the merged map only on success.
- Logging flushes the old file under the lock before reopening it. The lock test closes the
  parent's pipe writer before reading and reaps the child on early exit.
- Both publication modes flush the file before rename and the directory afterwards. The tests
  distinguish a failure after publication from one that must leave the old file intact.
- The clang-debug build at `-j 5` and core suite at `-j 4` passed through `scripts/heavy.sh`.
  All 71 cases and 1,212 assertions passed.
