# Review: app

Reviewed at `f6642c96`, 2026-12-20, by Sol 6.2 at high effort.

The shell has good windowless coverage of world composition, save and restore, and step publication.
Give each screenshot request a completion result first. A scripted run can currently report success
with a requested image missing.

## Findings

### 6. [bug] [medium] An accepted screenshot request can disappear before the frame is drawn

**Fixed 2026-12-20.**

- **Where:** `source/engine/app/src/Application.cpp:574,1660-1667,1737-1748` (the console command,
  `RunFrameLoop` and `Tick`), and `source/engine/render/src/vulkan/Renderer.cpp:341-348,3254-3267,3848-3860`
  (`Finish`, `Render` and `RequestScreenshot`).
- **Now:** The renderer holds one pending path. Two screenshot commands due on the same frame replace
  the first path with the second, and an automatic capture due on that frame can replace a console
  capture. A startup screenshot command followed by an untimed `quit` can leave the loop before
  drawing any frame. `Finish` drains submitted frames, so neither kind of lost request reaches the
  failure count promised in `docs/app-shell.md:251-259`.
- **Better:** Keep each accepted request until its frame is submitted and the PNG is written. Share
  one frame's readback among destinations due for that frame. Count requests left unsubmitted at
  shutdown as failures, including an automatic capture whose frame never came.
- **Checked:** The windowless probe ran the shell's command and frame loop with a renderer double
  matching the single pending path. Two frame-one captures submitted only the second path. A startup
  capture followed by `quit` submitted nothing. Both verdicts passed. Read the real request,
  submission and finish paths to confirm the same slot behaviour.
- **Effort:** medium, across the shell, the renderer's readback and the scripted capture tests.

### 7. [resilience] [medium] A failure on the last frame can still give the run a successful exit

**Fixed 2026-12-20.**

- **Where:** `source/engine/app/src/Application.cpp:1081-1094,1666-1681,2602-2617,2634-2651`
  (`Run`, `RunFrameLoop` and `Shutdown`), and `source/engine/app/src/RenderApplication.cpp:27-41`.
- **Now:** Closing the window can leave the last simulation step running beside the frame. The first
  wait is then in `Shutdown`, which logs its exception and clears it. A renderer exception from
  `Finish` also stops at teardown, before the screenshot count is copied. The run's verdict can
  pass even though the final step failed or the renderer could not finish.
- **Better:** Run final step publication and renderer completion on the normal exit path, where
  failures can reach the run's verdict. Keep destructor cleanup idempotent and noexcept, and let it
  release the subsystems even if normal completion threw.
- **Checked:** The probe let the existing `FailingWorld` throw in its third step, then exited the loop
  with that step still unpublished. The log had the error and the verdict passed. The same happened
  with a renderer double throwing from `Finish`. The existing test at
  `source/engine/app/tests/GameTests.cpp:1595` reaches the failed step before shutdown.
- **Effort:** small, in app completion and two windowless regression cases.

### 8. [bug] [medium] Reloading a scene strands its console displays

**Fixed 2026-12-20.**

- **Where:** `source/engine/app/src/Application.cpp:2024-2055,2135-2166` (`LoadScene`, `ReloadScene`
  and `SetDisplay`), `source/engine/app/src/Application.h:664-665` (`m_consoleScreens`),
  and `source/engine/ui/src/UiSystem.cpp:272-306` (`DestroyScreen` and `Screens`).
- **Now:** `display` attaches a surface by putting its handle on a scene entity. Reload discards
  that entity's placement while leaving the surface live in the UI and the console's map. The
  renderer still receives it and keeps its targets. The blank displays still occupy slots in the
  16-screen limit until their former entity and place are used again or the run ends.
- **Better:** Give console surfaces the lifetime of the scene in which they were made. At successful
  replacement, destroy those handles through `UiSystem` and clear the map. Leave game-owned surfaces
  under the game's control. Test that the new scene can use the released slots.
- **Checked:** The probe ran the `display text face` command from `source/test/frames/views.txt:241`
  on the screens bench and called the shell's reload. The scene went from one screen placement to
  zero, while `UiSystem::Screens` still returned one surface. The renderer retains targets for
  supplied handles in `source/engine/render/src/vulkan/ScreenRenderer.cpp:118-148`.
- **Effort:** small, in scene replacement and the app suite.

### 9. [bug] [medium] Ending a sequence clears a fade the game still owns

**Fixed 2026-12-20.**

- **Where:** `source/engine/app/src/Application.cpp:2300-2322,2968-2974,2998-3029`
  (`ShowSequence`, `SetFade` and `HoldForModels`), and
  `source/engine/app/include/jettison/app/Game.h:145-147` (`Shell::SetFade`).
- **Now:** The shell remembers the game's fade, but restores it only when the model hold ends.
  The sequence writes into the same renderer setting and writes zero as its fade ends. A game
  that asked for a persistent fade has to set it again after the sequence. The model hold,
  cinematic and game fade currently depend on which call last updated the renderer. Manifest's
  planned jump cutscene uses both the sequence and the streaming hold.
- **Better:** Resolve the active model hold, game fade and sequence fade in one place before drawing.
  Preserve the game's requested fade when the sequence stops or finishes. Check a game fade across
  a sequence ending, and a sequence fade across a model hold ending.
- **Checked:** The probe set a game fade of 0.5, showed a sequence fade of 0.75, then removed the
  sequence player. The renderer received 0 where the earlier game fade should have returned.
  Read the prefetch contract in `docs/rendering.md:969-976` and Manifest's
  `../manifest/docs/kanban/01-to-do/graphical-client/p9-ft-l70-a-jumps-cutscene.md:13-17`.
- **Effort:** small, in the shell's presentation phase and fade tests.

### 10. [dry] [medium] Manifest tests a hand-written copy of the shell's bindings

**Fixed 2026-12-20.**

- **Where:** `source/engine/app/src/Application.cpp:342-380` (action registration),
  `../manifest/source/apps/client/tests/ShellActions.h:10-38` (`DefineShellActions`),
  `../manifest/source/apps/client/tests/BindingsTests.cpp:44-50` and
  `../manifest/source/apps/client/tests/ScreensTests.cpp:812-816,950-955`.
- **Now:** The fixture repeats action names, types, contexts and defaults. The tests for binding
  conflicts and labels can pass after the shipped shell changes one of them. The fixture already
  omits the shell's pick, mouse drag, look and wheel actions.
- **Better:** Factor the shell's default registration into one windowless function used by the
  constructor and made available to downstream tests through test support. Keep setup of the active
  context stack with the caller. Have Manifest keep its expectations about labels and conflicts
  against the registered actions.
- **Checked:** `rg 'DefineShellActions|camera_orbit|toggle_saves' source ../manifest/source` found
  the two definitions and the fixture's three callers. Compared the definitions and traced the
  F5 assertions in Manifest's bindings and screens suites.
- **Effort:** small, in app registration, test support and Manifest's client fixtures.

## Looked at and sound

- The `clang-debug` build and app suite passed through `scripts/heavy.sh`, with CTest at `-j 24`
  (61 cases and 893 assertions). Six scratch probes ran without a window. The capture and renderer
  finalisation probes used a renderer double.
- The earlier fixes are present. The UI replays button events at their recorded position, restore
  hooks see the loaded snapshots, refused save and load commands fail scripted runs, and the
  renderer counts refused requests and PNG write failures. The smoke sequence fails on an unanswered
  pick or a watchdog close during the final settle. The common saves-list path reads a prefix, with
  a whole-file fallback, and the large-world test checks the bytes read.
- The shell and an independent host save the same world bytes. The suite checks step hashes with
  the side thread on and off and verifies delayed publication. The remaining panel-click ownership
  issue is in [the UI review](ui.md#findings).
