# Review: core

Reviewed at `09e287c9`, 2026-12-10, by Sol at high effort.

Core is in good order, and a failed file sink or callback no longer interrupts message delivery. The most
valuable change is to make the crash tail safe to read while another thread is logging. The current reader
can put later lines into an earlier snapshot.

## Findings

### 4. [bug] [high] The crash tail can race with logging and mix old and new lines

**Fixed 2026-12-10.**

- **Where:** `source/engine/core/src/Log.cpp:115-144` (`Tail`), `:156-171` (`State` and `GetState`),
  and `:309-332` (`LogTail` and `WriteLogTail`). The crash handler reads it at
  `source/engine/platform/src/Crash.cpp:752-757`.
- **Now:** The atomic count publishes bytes already written, but the next append can overwrite the same
  plain bytes while a reader scans or copies them. After the ring wraps, a crash on one thread can read an
  older count and then get a mixture of old and new lines from another thread. The scan and the string copy
  also race on ordinary C++ objects. Before logging is initialised, the signal path can enter `GetState`'s
  static initialisation and allocate sinks and formatters. The shell installs its handler before setting up
  the log file (`source/engine/app/src/Application.cpp:1248-1262`).
- **Better:** Give the tail constant-initialised storage independent of the sinks. Store bytes or chunks
  with their sequence positions in lock-free atomics. Copy from one published range into bounded scratch
  storage, check that the positions still match, and emit complete lines from the copy. Skip overwritten
  data and bound the work so a signal that stopped the writer can still get a report. Update
  `docs/runtime.md:89-92`, which currently promises whole data on the strength of the count alone.
- **Checked:** `build/reviews/modules/core/tail_overlap.cpp` stalled `WriteLogTail` on a 4 KiB pipe after
  it selected its range, then wrapped the ring again with ordinary log lines. The 65,268 bytes it returned
  contained lines from both before and after it selected the range. The current test at
  `source/engine/core/tests/LogTests.cpp:229-269` reads only after all logging stops.
- **Effort:** medium, in `Log.cpp`, the tail tests and the runtime contract.

### 5. [resilience] [medium] A save retry can succeed while its new directory still needs a flush

**Fixed 2026-12-10.**

- **Where:** `source/engine/core/src/File.cpp:212-240` (`CreateDirectoriesDurably`) and `:262-264`,
  `:306-312` (`WriteDurably`). The shell reports success at
  `source/engine/app/src/Application.cpp:2426-2439` after `source/engine/vfs/src/FileSystem.cpp:572-579`.
- **Now:** If the parent flush fails after `mkdir`, the directory is left in place. A retry sees it and
  skips that flush, then flushes the save and the directory holding it. The missing flush is one level
  higher, where the new directory itself is named. A second writer can see the same gap while the first is
  between `mkdir` and its parent flush. This breaks the durable-save guarantee in `docs/decisions.md:291-295`
  and `docs/persistence.md:178-181` on a file system that needs the parent flush.
- **Better:** Make the existing-directory assumption explicit by working from a known durable base. For
  the part of a path still being provisioned, flush each parent entry on a retry even if the directory is
  already visible. Keep the cheap path for saves in a directory whose creation completed. Extend the
  injected parent-flush failure test to retry and require the missed flush before success.
- **Checked:** `build/reviews/modules/core/directory_retry.cpp` injected one parent `fsync` failure, then
  saved to the same path. The retry succeeded and flushed the file and its directory, with no call on the
  failed parent. This checks the call order. Power-cut recovery would require a file-system fault test.
- **Effort:** medium, in the directory helper, its callers that provision save roots, and the fault tests.

### 6. [resilience] [medium] A failing final flush leaves the log file sink installed

**Fixed 2026-12-10.**

- **Where:** `source/engine/core/src/Log.cpp:260-305` (`InitLogging`, `ShutdownLogging` and `FlushLogging`).
- **Now:** If buffered Info lines encounter a full disk at shutdown, the flush throws before the file
  sink is removed. The failure is silent and the next log still tries the old file. An explicit flush
  also swallows the failure and retains the sink. Reinitialising can fail during the old file's flush,
  even if the new sink opened successfully.
- **Better:** Use one file failure path for message delivery and explicit flushes. Detach the file during
  shutdown even if its final flush fails, and report the failure once through the tail and stderr.
  A successfully opened replacement should take over even if retiring the old sink fails.
- **Checked:** `build/reviews/modules/core/shutdown_flush.cpp` logged one buffered Info line to
  `/dev/full` and shut down. The shutdown gave no warning. An Error logged afterwards produced the
  file-sink failure warning, proving the sink survived shutdown. Read the reinitialisation path.
- **Effort:** small, in `Log.cpp` and the sink failure tests.

### 2. [structure] [medium] Two of the three configuration layers are used only by tests

**No longer holds 2026-12-10:** `176a1d18` left `Config` one map; its `Defaults` and `CommandLine` layers had only test callers, and the shell takes a flag over a setting over its default at the read.

- **Where:** `source/engine/core/include/jettison/core/Config.h:21-26` (`ConfigLayer`) and
  `source/engine/core/src/Config.cpp:201-216`, `:237-251` (`Find` and `SaveUserLayer`).
- **Now:** The shell and input always load and write `User`. The shell already applies precedence at
  the read sites, such as flags over settings over defaults
  (`source/engine/app/src/Application.cpp:1370-1385`).
  The reverse layer search, fallback within the layer stack and omission of values equal to defaults
  are exercised only by core's own tests.
- **Better:** Keep one map with typed getters and the same nested YAML when the shell owns precedence.
  If the engine should own precedence, populate defaults and command-line values in the shell and read
  the resulting setting once. The single-map version is the smaller change for today's callers.
- **Checked:** Read the settings loader, renderer and audio settings, and input's binding and joystick
  writers. Every external `ConfigLayer` use in Jettison selects `User`. Manifest has no `Config.h` include.
- **Effort:** small, across core, app, input and the configuration section of `docs/runtime.md`.

### 3. [simplify] [medium] Six callers convert binary payloads to text views to hash them

**No longer holds 2026-12-10:** `8fa4ab54` gave `Fnv1a64` a `std::span<const std::byte>` overload, pinned against the text overload, and the binary callers in Jettison hash their bytes through it; Manifest's two, its own repository's, can do the same.

- **Where:** `source/engine/core/include/jettison/core/Hash.h:8-22` (`Fnv1a64`).
- **Now:** Model, save, cook, world-content and journal code each casts bytes to `const char *` to call
  the string overload. The interface and `docs/runtime.md:146-147` describe short names, yet the same
  function stamps entire files and serialised records.
- **Better:** Add a `std::span<const std::byte>` overload sharing the existing unsigned-byte loop.
  Use it at the binary call sites and delete the cast-only helpers. Keep the compile-time string vectors
  and pin the byte overload with a vector containing zero and a byte above 127.
- **Checked:** Read `source/engine/geometry/src/GltfFile.cpp:1812`,
  `source/engine/sim/src/SimWorld.cpp:453-456`,
  `source/tools/cook/CookTree.cpp:453-456`, `source/engine/host/src/WorldContent.cpp:17-20` and `:35`,
  `../manifest/source/game/host/src/Journal.cpp:129-133` and
  `../manifest/source/game/content/src/ContentIdentity.cpp:38-40`. The journal also hashes
  `std::uint8_t` content at `:256-257`. Those callers can use `std::as_bytes`.
- **Effort:** small, across the header, hash tests and six consumer files in Jettison and Manifest.

## Looked at and sound

- The locked `clang-debug` build passed. The locked core suite passed 43 cases and 304 assertions in 0.89 s.
- The previous log-delivery finding is fixed. The tests exercise a full log file, a throwing callback
  followed by a working one, and an Error readable from the file before shutdown.
- The write paths flush the file before the rename and its containing directory after it, as decided.
  The injected failures cover both replace modes. The same-file race test leaves one complete winner.
- Read the advisory lock against Manifest's world and token callers, and checked the assertion reports,
  the debug string table, resource handle generations and the engine version against their consumers.
