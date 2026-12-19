# Review: core

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The durable writes and crash tail have good coverage, including the failures from the last review.
The most useful change is to check that the settings file read in full before parsing it, so a read
failure cannot cost the player their settings.

## Findings

### 7. [resilience] [medium] A failed first read can pass for an empty settings file

**Fixed 2026-12-20.** Only a read that fails once passed for empty: one that goes on failing already threw,
though without naming the file. `ReadFile` and `ReadTextFile` also refuse a directory by name now.

- **Where:** `source/engine/core/src/Config.cpp:124-126` (`Config::Load`) and
  `source/engine/app/src/Settings.cpp:52-65,74-95` (`Settings::Load` and `Save`).
- **Now:** If the file opens but the first read fails, yaml-cpp can return a null node just as it
  does for an empty file. The shell then reports success and leaves `m_unread` clear. If the disk
  recovers, changing a binding can replace the original settings without the copy promised in
  `docs/persistence.md:251-253`.
- **Better:** Keep the missing-file check, then use `YAML::Load(ReadTextFile(path))`. Core already
  checks the byte count and names the file on failure. Test a failed read after open and check that
  the previous map survives and the shell keeps the unread file on the next save.
- **Checked:** Traced the pinned `build/clang-debug/_deps/yaml-cpp-src/src/parse.cpp:22-37` and
  `stream.cpp:125-128,203-214,318-342`. The first `get()` can report EOF on a stream error and the
  parser treats a stream that is no longer good as exhausted. No disk fault was injected.
- **Effort:** small, in core and the settings tests.

### 8. [bug] [medium] Reopening the same log can put old lines into the new file

**Fixed 2026-12-20.**

- **Where:** `source/engine/core/src/Log.cpp:104-108,325-338` (`MakeFileSink` and `InitLogging`).
- **Now:** The new sink truncates the file before the old sink flushes. An Info line still buffered
  on the old stream gets appended to the empty file. Earlier lines already flushed disappear, so
  which old lines survive depends on buffering. Another thread can also log between those operations.
- **Better:** Under the logging lock, flush the old sinks before opening the replacement file.
  Swap only on success. Report any flush failure once even if opening the replacement throws.
  Test two initialisations on one path with a short Info line between them and check the file
  contains only the second run.
- **Checked:** Read the pinned `build/clang-debug/_deps/spdlog-src/include/spdlog/details/`
  `file_helper-inl.h:26-52,71-75`. It truncates with a separate open and writes in append mode.
  `source/engine/core/tests/LogTests.cpp:182-190` switches paths. The shell opens its log once.
- **Effort:** small, in logging and its tests.

### 9. [tests] [medium] The lock test can wait forever if the child fails to start

**Fixed 2026-12-20.**

- **Where:** `source/engine/core/tests/FileTests.cpp:619-653` (the killed holder test).
- **Now:** The parent keeps its own write end of the readiness pipe open while reading. If the
  child exits before signalling, the parent never sees EOF. If the child's write fails, it still
  pauses. An exception in the parent before the kill can also leave the child paused indefinitely.
- **Better:** Close the unused pipe end in each process immediately after the fork. Have the child
  exit on acquisition or signalling failure. Give the parent a scope guard that kills and reaps
  the child on early exit and disarm it after the normal wait.
- **Checked:** Traced the pipe owners and the throw from `source/engine/core/src/FileLock.cpp:20-23`
  in `TryAcquire`. The passing case reaches both closes. A child forced to exit before writing
  should make the test fail promptly.
- **Effort:** small, confined to the test.

## Looked at and sound

- The build and core suite passed through `scripts/heavy.sh` with the clang-debug preset and
  CTest at `-j 24`. All 66 cases and 1,183 assertions passed.
- The crash reader copies atomic bytes and discards the overwritten prefix before writing.
  The full-disk tests cover explicit flush, shutdown and replacement of a failing sink.
- Directory creation retries a failed parent flush under the provisioning lock. Both rename modes
  keep the file flush before publication and the directory flush after it.
- Checked the single settings map and byte hash overload against engine and Manifest callers.
  Manifest's journal now hashes record bytes directly.
