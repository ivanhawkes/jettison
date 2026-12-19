# Review: host

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The session keeps hook order and teardown simple, and the shell and host now share package checks.
The first change to make is to keep the scripts a session runs inside the world directories.
A server pack can lose a working script and still match the original world.

## Findings

### 6. [bug] [high] A server pack can drop a working script without changing the world digest

**Fixed 2026-12-20.**

- **Where:** `source/engine/host/src/Session.cpp:147-153` (scripts phase),
  `source/engine/host/src/Package.cpp:134-151` (`WriteServerPack`),
  `source/engine/host/src/WorldContent.cpp:19-29` (`Describe`) and
  `source/engine/script/src/ScriptHost.cpp:1159-1162` (`Load`).
- **Now:** A definition under `defs/scripts` can name a module at the package root. A session loads
  it there, but the packer and digest include only world directories. The packed server logs a
  missing module and carries on without its handlers. The client's content check passes. This
  breaks the split by directory in `docs/decisions.md:404-412`.
- **Better:** At session load, check the final layered module path against `kWorldDirectories`
  before reading it. Log and skip an out-of-tree script under the existing optional script rule.
  Leave standalone script hosts free to use their own paths. Put the examples and fixtures under
  `scripts/`. Run the same event through the loose mod and its server pack and compare commands.
  Also check that changing only the module bytes changes the digest.
- **Checked:** `build/reviews/modules/host/probe.cpp` ran two server sessions with the suite's
  `keys.wasm` at the mod root. The directory loaded one module, its server pack loaded zero and
  the world descriptions compared equal. Both projects use this layout in working tests at
  `source/engine/script/tests/ScriptTests.cpp:1261-1282` and
  `../manifest/source/game/host/tests/JournalTests.cpp:961-976`. See also `docs/scripts.md:320-330`.
- **Effort:** medium, in host, script loading, the guide and both projects' fixtures.

### 7. [resilience] [medium] Server filtering reopens every retained pack outside the start-up error handler

**Fixed 2026-12-20.**

- **Where:** `source/engine/host/src/Session.cpp:115-128,166-181` (`Session`, `LeaveOutClientPackages`)
  and `source/engine/vfs/src/FileSystem.cpp:329-374` (`AddMount`).
- **Now:** Even with no cosmetic packages, the server opens every retained source twice and reads
  its description twice. The second open repeats pack verification and can select a different
  release from the one whose side was checked. If the path has gone, a plain runtime error escapes
  without the phase and source promised by `docs/simulation.md:406-408`.
- **Better:** Let VFS discard selected mounts while keeping the open sources and their order.
  Read each description once, filter before checking requirements, then check the retained
  descriptions against the retained prefix. Keep the existing per-source error handling.
- **Checked:** The same probe renamed the mounted pack in `Game::RegisterTypes`, between mounting
  and filtering. The second open threw outside `StartupError`. Add this case to the server test
  and check that the original release still loads alongside a cosmetic package that gets dropped.
- **Effort:** medium, in VFS, session construction and the host tests.

### 8. [resilience] [medium] The digest assumes every listed loose file still exists when read

**Fixed 2026-12-20.**

- **Where:** `source/engine/host/src/WorldContent.cpp:23-28` (`Describe`) and
  `source/engine/vfs/src/FileSystem.cpp:117-121,231-245,575-583` (`ReadRangeIf`, `Open`, `ReadInMount`).
- **Now:** A rebuild can remove a loose definition or module after the directory walk. The read
  then returns an empty optional. Dereferencing it is undefined behaviour during the content
  check, where the caller expects a read error.
- **Better:** Keep the read result, check it and throw with the mount and virtual path on a miss.
  Skipping the file would publish an incomplete digest.
- **Checked:** Traced the missing-file return through VFS and the unchecked dereference. I did
  not force the timing. Test with a controlled removal after listing and before opening the file,
  checking the diagnostic and that no description is returned.
- **Effort:** small, in the digest loop and its test.

## Looked at and sound

- The clang-debug build and host suite passed through `scripts/heavy.sh` with CTest at `-j 24`.
  All 13 cases and 173 assertions passed. The scratch build and run used the same wrapper.
- A pack replaced after start-up still describes the open release. Writable mounts stay out.
  The shell shares `CheckPackage` and Manifest passes server mode through to the session.
- A failed hook stops later hooks and releases the world before the game. A bad optional script
  patch leaves the other definitions intact. Empty world directories fail packing and a
  collision-only package succeeds.
