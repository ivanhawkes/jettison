# Review: core

Reviewed at `a7ac065d`, 2026-12-08, by Fable at high effort.

The module is in good order: the durable writes, the lock, the assertions and the hashes do what their headers
say, and the suite fails each system call under a write in turn. The one thing most worth doing is to stop a
log call throwing: today a log file that cannot be written ends the run, or hangs it, from whichever line logs
next.

## Findings

### 1. [resilience] [high] A log call throws when its file cannot be written, and its callers do not expect it

**Fixed 2026-12-09.**

- **Where:** `source/engine/core/src/Log.cpp:193-204`, `LogMessage`; the contract in
  `source/engine/core/include/jettison/core/Log.h:71-89` and `:118-121`.
- **Now:** `LogMessage` calls spdlog's sinks itself, so nothing stands where `spdlog::logger` catches a
  sink's failure (spdlog's `logger-inl.h:138-151`). The file sink throws `spdlog_ex` when `fwrite` or
  `fflush` fails (`details/file_helper-inl.h:72`, `:103`): a full disk, a quota, a state directory gone
  read-only. A callback that throws leaves the same way. The exception comes out of `Core::Log` into whoever
  logged, and the loop it left never reaches the tail or the callbacks, so the crash report and the console
  miss the line too. What follows depends on who logged:
  - In the frame loop it reaches the shell's one catch (`app/src/RenderApplication.cpp:32`) and the run ends,
    at the first Info line after stdio's 4 KiB buffer fills.
  - A handler that logs what it caught throws again from inside the handler
    (`script/src/ScriptHost.cpp:1223-1225`, and every `catch` of that shape).
  - `script/src/ScriptHost.cpp:600` logs from under WAMR's C frames and `physics/src/JoltRuntime.cpp:32`
    from under Jolt's. Audio alone guards its own (`audio/src/AudioSystem.cpp:199-215`, `LogInCallback`), and
    tests the guard with a sink that throws (`audio/tests/AudioTests.cpp:828-851`).
  - On a thread with no catch of ours, as Jolt's job threads are (`physics/src/PhysicsWorld.cpp:676`),
    `std::terminate` runs with the stack not unwound and the log's lock still held, and Platform's terminate
    handler logs first (`platform/src/Crash.cpp:860-873`): the process hangs, with no report.
- **Better:** Make `LogMessage` `noexcept` and keep each failure where it happened. Append to the tail
  first: it cannot fail, and it is what a crash report carries. Then each sink in its own `try`, then each
  callback in its own. A file sink that fails is dropped and said once, at Warning, through what is left
  ("the log file stopped taking writes: ..."), rather than failing at every line after; stderr's sink does not
  throw (it ignores `fwrite`'s result, `sinks/ansicolor_sink-inl.h:116-123`), so it stays first, as
  `ShutdownLogging` assumes. `Log.h` then promises that a log call does not throw for a sink or a callback,
  and audio's guard is left guarding only the formatting. Two tests: `InitLogging(Severity::Trace,
  "/dev/full")`, an Error line, and check that nothing is thrown, a callback heard it and the tail has it;
  and a file read before `ShutdownLogging`, since the flush at Error is checked nowhere
  (`tests/LogTests.cpp:160-174` reads the file only after the shutdown has flushed it).
- **Checked:** `build/reviews/modules/core/log_full.cpp`, against the built library. With `/dev/full` as the
  file, an Error line threw "Failed flush to file /dev/full: No space left on device", the callback heard
  nothing and the tail did not have the line; Info lines of 200 bytes threw from the sixteenth; a callback's
  exception came out of `Log`. `log_hang.cpp`: a `std::thread` logging that Error, under a terminate
  handler that logs as `Crash.cpp`'s does, entered the handler and was still running 10 s later.
- **Effort:** small: `Log.cpp`, the contract in `Log.h`, two tests, and the comment on audio's guard.

### 2. [structure] [medium] Two of `Config`'s three layers are filled by nothing but its own tests

- **Where:** `source/engine/core/include/jettison/core/Config.h:21-26` (`ConfigLayer`);
  `source/engine/core/src/Config.cpp:201-216` (`Find`) and `:237-251` (`SaveUserLayer`'s defaults).
- **Now:** Every `Set`, `Unset` and `LoadLayer` outside core names `ConfigLayer::User`: eight sites in
  the shell and input (`app/src/Application.cpp:558`, `:1425`, `:2292`, `app/src/Settings.cpp:51`,
  `input/src/Actions.cpp:340-342`, `input/src/Joysticks.cpp:122-124`) and five in input's tests. The shell
  does the layering by hand where it reads: `Application.cpp:1359-1372` puts a flag over a setting over a
  `value_or` default, and `:1486` a default under a setting. So the search through layers, the skipping of a
  layer whose value does not read, and `SaveUserLayer` leaving out the defaults run only in
  `ConfigTests.cpp`, and each caller passes an argument that has one value. `docs/runtime.md` lists it
  as a limit; no card takes it up.
- **Better:** One of two, and it is the developer's choice. Cut: `Config` is one map and its file
  (`Set(key, value)`, `Unset`, the three `Get`s, `Load`, `Save`), and layers come back when a
  `--set key=value` flag or a settings screen's "reset to default" wants them. Or fill: the shell sets
  `Defaults` once at start-up and puts its flags into `CommandLine`, so `:1359-1372` become plain reads and
  the file stops holding values equal to the defaults. The cut is the smaller and leaves nothing unused; I
  would take it.
- **Checked:** `rg 'ConfigLayer::(Defaults|CommandLine)' source ../manifest/source` finds `Config.cpp` and
  `ConfigTests.cpp` only, and Manifest includes `Config.h` nowhere.
- **Effort:** small either way: `Config.h`, `Config.cpp`, `ConfigTests.cpp`, the thirteen call sites and
  the configuration section of `docs/runtime.md`.

### 3. [simplify] [medium] `Fnv1a64` hashes bytes at six sites, each through a cast of its own

- **Where:** `source/engine/core/include/jettison/core/Hash.h:8-22`. The callers:
  `geometry/src/GltfFile.cpp:1777`, `sim/src/SimWorld.cpp:449`, `tools/cook/CookTree.cpp:453-456`
  (`HashBytes`), `host/src/WorldContent.cpp:17-20` (`AsText`, for `:35`), and Manifest's
  `game/host/src/Journal.cpp:129-133` (`Checksum`) and `game/content/src/ContentIdentity.cpp:38-40`.
- **Now:** The function takes a `std::string_view`, and its comment says it hashes "short names, where
  xxHash's throughput does not show". Most of its callers outside tests hash a file's, a save's or a
  journal's bytes, so each writes `reinterpret_cast<const char *>`, three of them in a helper that does only
  that, and the comment misleads whoever next has something large to hash.
- **Better:** A second overload in `Hash.h`, `constexpr std::uint64_t Fnv1a64(std::span<const std::byte>)`,
  over the one loop, so the pinned values cannot part; the six casts and three helpers go. The comment says
  that it is the engine's hash for content as well, and gives its speed, below.
- **Checked:** read the six sites. `build/reviews/modules/core/fnv_speed.cpp` over 256 MiB: 948 MiB/s at
  `-O2` and 320 MiB/s at `-O0`. A 100 MiB model's stamp is a tenth of a second in a release build and a
  third in a debug one, so nothing here asks for a faster hash, which would move every pinned value.
- **Effort:** small: `Hash.h`, a line in `HashTests.cpp`, four files here and two in Manifest.

## Looked at and sound

- **The suite** builds and passes (`ctest -R '^core$'`, 0.91 s).
- **Durable writes** (`File.cpp`): the order of the flushes, a partial per write, the sweep of abandoned
  partials, a failure at each call, and writers racing for one new file; the suite covers each and I found no
  path that leaves a partial or a half-written file. A durable write costs 5.65 ms here against 0.06 ms
  unflushed (`write_cost.cpp`, 200 files of 64 KiB). The cook writes its outputs so
  (`tools/cook/CookTree.cpp:1192-1202`, `:1336-1343`), under a second of flushes over today's 130 test files,
  and worth a look only if a cook comes to write thousands of files.
- **Config's file**: values YAML could read as null, a comment or a list (`null`, `~`, empty, `#hash`,
  `- dash`, padded with spaces) come back as written (`config_probe.cpp`), and the sorted keys do keep a
  map's keys adjacent. A value of the wrong type warns at every read (100 reads, 100 warnings), which is right
  while settings are read at start-up and on a command (`Application.cpp:1360`, `:1372`, `:1463`) and
  would flood the tail from a read each frame.
- **The log's tail and lock**: the ring's wrap, its count published after its bytes, and the reader that takes
  no lock. The console's callback takes only its own lock and never logs under it
  (`ui/imgui/src/Console.cpp:277-288`), so no two locks are taken in both orders.
- **Assertions, `StringId`, `Handle`, `FileLock`, the version**: read against their callers; nothing to
  change. `docs/runtime.md`'s account of core and `docs/persistence.md`'s of the durable writes match the
  code.
