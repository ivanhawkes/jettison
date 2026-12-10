# Review: app

Reviewed at `250788ef`, 2026-12-09, by Sol at high effort.

The shell keeps game rules in its consumers and gives them a tested path through start-up, stepping and
persistence. Fix pointer event delivery first, because a long frame can make a click run the command on
a different button.

## Findings

### 1. [bug] [high] A queued click can activate the wrong button

**Fixed 2026-12-10.**

- **Where:** `source/engine/app/src/GlfwInput.cpp:101` and `:125`, `OnScroll` and `OnMouseButton`;
  `source/engine/app/src/Application.cpp:1576`, `FeedGameUi`. Manifest's market binds each row's
  controls to that item's ID in `../manifest/mods/manifest/ui/manifest/market.rml:56` and `:65`.
- **Now:** The callbacks queue button and wheel events without cursor coordinates. After GLFW drains the
  queue, the shell moves RmlUi to the cursor's final position and delivers every event there. Click one
  market row and move to another within a long frame and the other row can receive the purchase.
- **Better:** Queue cursor moves in the same stream as button and wheel events, or record the cursor
  position in each pointer event. Replay the ordered positions in frame pixels before their associated
  button or wheel events. Keep the final hover position for the next frame. Test a press and release on
  A followed by a move to B in one poll, and a press on A with release over B.
- **Checked:** `build/reviews/modules/app/probe.cpp` ran the actual app callbacks and RmlUi over a
  two-button document. A stationary click reached A. The same click followed by movement before the
  input phase reached B. The probe supplied GLFW events without a window.
- **Effort:** small, in the GLFW adapter, the game's UI feed and the windowless input test.

### 2. [resilience] [medium] A load can report failure after replacing the world

**Fixed 2026-12-10.**

- **Where:** `source/engine/app/src/Application.cpp:2443`, `LoadFrom`;
  `source/engine/app/include/jettison/app/Game.h:211`, `Game::Loaded`;
  `../manifest/source/apps/client/ClientGame.cpp:574`, Manifest's restore hook.
- **Now:** The shell commits the new world, calls `Loaded`, then replaces the script store, clears the
  pick and refreshes the snapshots. The hook sees the loaded registry beside the previous world's
  presentation state. If the hook fails while restoring game state or rebuilding its screens, the
  catch says “Not loaded” and resumes the frame with the new world, old script store and old snapshots.
- **Better:** Keep recoverable refusals in the read and validation phase. After committing the world,
  install its script store and refresh the shell's snapshot and pick state before calling the game's
  restore hook. Define when that hook can edit the world and how those edits are resynced. Route a
  post-commit exception to the run's failure path, with a message that names the failed restore phase.
- **Checked:** The windowless probe saved at 0 s, stepped to 1/60 s and loaded a valid save. The hook
  saw world time 0 s and snapshot time 1/60 s. Its exception gave a false result and left that split
  intact. The refusal test at `source/engine/app/tests/GameTests.cpp:699` exercises `ReadSave`.
- **Effort:** medium, in the load boundary, the hook contract, the persistence diagram and app tests.
  Ground and Manifest should each exercise their restore hook after the change.

### 3. [resilience] [medium] Scripted runs can succeed after a refused load or a failed capture

**Fixed 2026-12-10.**

- **Where:** `source/engine/app/src/Application.cpp:469`, save and load commands, `:1694`,
  `RunCommandLine`, and `:1732`, the capture check. The renderer's request and write are in
  `source/engine/render/src/vulkan/Renderer.cpp:3762` and `:3805`.
- **Now:** The save and load commands discard the operation's failure result. The error reaches the
  log, while `--run` only sees errors printed as console command failures. A scheduled load of a
  missing save can therefore leave a capture showing the starting world. The one-shot screenshot
  path also treats an empty request slot as success, including when the renderer refused the
  request. PNG write failures are logged after the shell has decided it has a shot. This breaks
  the scripted-run contract in `docs/app-shell.md:239` and `:254`.
- **Better:** Return a command failure with its reason through the console's execution path. Keep
  the keyboard and UI actions recoverable in interactive play. Give each screenshot request an
  outcome that survives draining the final GPU frames and covers the write. Use that outcome for
  the process exit status. Test a missing save and an output path that names a directory.
- **Checked:** The windowless probe ran `load missing` through `RunCommandLine` and it returned
  normally. An unknown command threw through the same path. Traced the capture request, the
  final-slot write and the ignored `WriteScreenshot` result. The GPU path was read only.
- **Effort:** medium, across app command handlers, renderer capture completion and regression tests.

### 4. [tests] [medium] The smoke run accepts a timed-out pick and can pass before its final settle

**Fixed 2026-12-10.** The sequence's part: a lost pick and a watchdog close during the settle
fail, and the watchdog reads the steady clock. Left: Ground naming its fixture's expected hit, which
needs the centre hit read from a ground smoke run (Xvfb), not run here.

- **Where:** `source/engine/app/src/SmokeSequence.cpp:56`, `Advance`, and `:213`, `Passed`;
  `source/engine/app/src/Application.cpp:1084`, the time sent to the sequence, and `:2505`,
  the pick action. The stage promises are in `docs/app-shell.md:327` and `:344`.
- **Now:** The pick timeout clears the pending state, and the verdict ignores the pick count.
  The shell's own action counts a miss as an answer, so Ground can also lose the centre hit and
  pass. The verdict becomes true as soon as the final stage begins. A watchdog close during settle
  can then pass. With `--frame-step` the shell feeds the watchdog presentation time, which stops
  during loading.
- **Better:** Set a terminal verdict when the final settle succeeds or the watchdog expires.
  Use steady wall time for the watchdog. Let consumers distinguish a skipped pick, an expected hit
  and a failed pick, and have Ground name the expected hit for its fixture. Keep the existing
  allowance for one handled resize. Add cases for a missing answer, an early close and a timeout
  during the final settle.
- **Checked:** The probe's unanswered pick timed out with `picks=0`. `Passed()` was true before the
  close action and stayed true when the watchdog closed the run. Read the Ground smoke hooks and
  `scripts/smoke-test.sh:370`, which checks the rover's driving and turning.
- **Effort:** medium, in the sequence, the shell's pick adapter and Ground's smoke hook.

### 5. [speed] [medium] Opening the saves list reads and copies the complete saves

**Fixed 2026-12-10.**

- **Where:** `source/engine/app/src/Saves.cpp:79`, `BuildSavesScreen`;
  `source/engine/app/src/Application.cpp:488` and `:1556`, the console list and saves screen;
  `source/engine/sim/src/SaveGame.cpp:155`, `ReadInfo`.
- **Now:** Both lists read each whole file on the frame thread, even though only the opening record
  is used. The screen's conditional expression makes a second full copy of each successful read.
  It repeats this work on every opening and after a save while the list is visible. The duplicate
  console path also dereferences an empty read if a save disappears between listing and opening it.
- **Better:** Share one per-slot metadata reader and use it for both lists. Remove the vector copy.
  Let `SaveGame` read the archive header and first record through bounded VFS range reads, using
  the same file identity for successive ranges. Keep the per-row error when a file disappears or
  its metadata cannot be read. Assert that listing reads only metadata when the world bytes grow.
- **Checked:** With 16 copies of Manifest's existing debug smoke save, the probe read 49,097,088
  bytes in 7.1 ms in one local run. The first 4 KiB of one file decoded the same metadata. The
  archive puts its dictionary before the records (`source/engine/serialise/src/BinaryArchive.cpp:76`).
- **Effort:** small for sharing the list and removing the copy. Medium for the range-backed reader
  and tests across app, sim and serialisation.

## Looked at and sound

- The `clang-debug` build and `app` suite passed through `scripts/heavy.sh`. The extra probes used
  fake GLFW callbacks and the built libraries, with no window.
- The shell and independent host save the same bytes for the test world. The app suite also checks
  identical step hashes with the step thread on and off, delayed snapshot publication and propagation
  of a failed step to later world access.
- The neutral start-up test checks the shell's services and staged asset boundary. Ground, the belt
  benchmark, the render test, Flotsam and Manifest use the same entry point.
- The mount tests cover disabled and missing mods, pinned keys and layered definitions over a pack.
  Shared package validation is tracked in [the host review](host.md#findings). The existing input
  latch and gamepad feeder findings are in [the input review](input.md#findings).
