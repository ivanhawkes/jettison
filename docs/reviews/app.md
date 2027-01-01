# Review: app

Reviewed at `68f6fee3`, 2027-01-01, by Astra 6.3 at medium effort.

The shell has strong windowless tests for world composition, restoration and frame completion.
Give recorded commands one place on the picture timeline first. A change in sample count can move
a scripted cut by a picture between the preview and the final recording.

## Findings

### 11. [bug] [medium] Timed commands affect different pictures at different sample counts

- **Where:** `source/engine/app/src/Application.cpp:2754-2761,2809-2819` (`RunDueCommands`, `Tick`),
  `source/engine/app/src/Recorder.h:102-107` (`TakesLines`) and
  `source/engine/app/src/Recorder.cpp:95-125,183-199` (`RecordTimeline::Next`, `Advance`).
- **Now:** The shell asks the previous tick whether to run commands. At one sample the whole tick
  has already drawn its picture. At four it has drawn nothing and all four samples still lie ahead.
  A camera change due at the same second therefore reaches different pictures. Even with no loading,
  `@2` can change the first picture. This also matters when the recording script starts a fresh run
  for each stretch, since the lead uses one sample per picture.
- **Better:** Have the timeline announce each whole frame once, including frame one at time zero.
  Dispatch its lines before drawing any of it, using that frame's number and time. Keep that dispatch
  consumed across loading waits and redraws. Test the first picture affected by both kinds of line
  at one and four samples, including a stretch that starts on the change.
- **Checked:** A windowless loop used `Recorder`, `TakeDueCommands` and the order in `Tick` at 60 Hz.
  A line due at 1/60 s ran after two pictures at one sample and after one at four. Frame two's line
  ran after one and zero respectively. No GPU timing was involved. See `docs/recording.md:115-120`.
- **Effort:** medium, in the recorder, shell tick and recording tests.

### 12. [bug] [medium] Checking content writes the player's mod list

- **Where:** `source/engine/app/src/Application.cpp:1780-1784,1802-1816,1966-1971` (`DescribeContent`,
  `CheckContent`, `InitResources`) and `source/engine/app/src/Mounts.cpp:188-203,246-272` (`MountAssets`).
- **Now:** Running `--check` with a newly installed mod records it as enabled in `config/mods.yaml`.
  The same write can pin a signer's key. It occurs before the world is checked, even if that check
  later fails. This breaks the promise in `docs/app-shell.md:320` and
  `source/engine/app/src/Description.cpp:143-145`. The description run shares the write path.
- **Better:** Separate resolving the list from saving additions and pins. Read the player's order,
  disabled entries and pins for both inspection commands, then leave the resolved list in memory.
  Only a normal start should commit the changes.
- **Checked:** Ran `render_test --check` with a scratch user directory, an empty config directory and
  one mod called `extra`. The check passed and created `mods.yaml` with `extra` enabled. Traced the
  pin write and the description path in source.
- **Effort:** small, in mount setup and the windowless command tests.

### 13. [bug] [medium] Live display changes bypass command-line and shot overrides

- **Where:** `source/engine/app/src/DisplayControl.cpp:406-417,608-612,723-736` (`Held`, `Settings`, `Set`)
  and `source/engine/app/src/Application.cpp:3954-3968,4763-4770,4994-4999` (`ShowShotsHair`,
  `SetCinematicHair`, `SetDisplaySetting`).
- **Now:** With `--best`, choosing off for plants, probe updates or light shafts immediately turns
  them off while the screen still reports high until restart. The setters pass the player's choice
  straight through. Hair has a second route around an override. A setting changed during a cinematic
  shot goes to the renderer and the shot then restores the old choice, losing the change for this run.
- **Better:** Use the same effective levels as `Fill` for the three setters. Pass the effective hair
  choice through the shell's existing `SetCinematicHair` so it updates the value due after the shot.
  Keep saving the player's choice separately. Exercise both through `Shell::SetDisplaySetting`.
- **Checked:** With the three arguments high, the renderer double reported all three off while every
  `current` was high. The Vulkan setters store those levels directly in
  `source/engine/render/src/vulkan/Renderer.h:490-520`. Starting with hair off, choosing true during
  a shot left true in the file and false on the renderer after the shot. The test at
  `source/engine/app/tests/GameTests.cpp:1655-1692` changes hair through the game's other entry point.
- **Effort:** small, across display control, the shell and their tests.

### 14. [bug] [medium] The settings command saves a change before reporting that the key does not exist

- **Where:** `source/engine/app/src/Application.cpp:4957-4964,4974-5028` (`Keep`, `DisplaySettings`,
  `SetDisplaySetting`, `SayDisplaySetting`).
- **Now:** The console sets and saves a recognised key, then looks for it in the list offered by the
  current content. Without a subtitles document or any shakes, the corresponding keys are hidden.
  A script can fail and still change the player's preferences for the next run with different content.
- **Better:** Use the same availability check for reading and changing a key. Reject a hidden key
  before calling the setter, then fetch the new value for the reply after a successful change.
  Check that a refused command leaves both the live choice and the settings file untouched.
- **Checked:** Ran the line from `docs/recording.md:89`, `setting ui.subtitles false`, in a windowless
  shell without the document. The run reported that the key was no display setting. The player's
  file contained `subtitles: false`. Traced the equivalent filter for rumble.
- **Effort:** small, in the shell's settings command and game tests.

### 15. [speed] [medium] Disabled navigation drawing still waits for the simulation every frame

- **Where:** `source/engine/app/src/Application.cpp:1220-1229,1453-1473,4584-4592,4661-4665,4700-4712`
  (step launch, `shell.bodies`, `DrawNavigation`, `World` and `FinishStep`).
- **Now:** The shell asks for the live world and its physics service before checking whether there
  is a space to draw. With navigation off, this still joins any outstanding step ahead of resource
  updates, UI and rendering. The belt benchmark opts into overlapping those steps with drawing at
  `source/test/belt_benchmark.cpp:220-223` and pays for a wait it never requested.
- **Better:** Return on an empty pick space before calling `World()`. Keep the wait when the overlay
  needs the live registry. Extend the side-thread test to check that a disabled draw leaves the step
  outstanding for its normal owner, without asserting elapsed time.
- **Checked:** Ran the simulation and sync phases of a windowless shell with `StepsBesideFrame` on.
  Calling `DrawNavigation` with navigation off changed `m_stepping` from true to false. Traced the
  wait against `source/engine/app/include/jettison/app/Game.h:366-374`. No frame speedup measured.
- **Effort:** small, in the overlay and the game tests.

### 16. [bug] [medium] Closing after a HUD change can lose the last panel layout

- **Where:** `source/engine/app/src/HudPanels.cpp:198-211,407-410,435-452` (`Place`, `Update`, `Command`)
  and `source/engine/app/src/Application.cpp:2174-2188,4339-4341` (`InitUi`, `Shutdown`).
- **Now:** A move or hide changes the in-memory settings. The first update records that a save is
  due and only a later quiet update writes it. Closing in that interval destroys the panels with
  the change still pending. A scripted layout followed by quit can therefore succeed and disappear.
- **Better:** Give the panels a flush operation that saves once if either dirty flag is set. Call it
  on normal close while settings and input are available. Keep the delay during drags. Test by
  reopening the saved file after zero, one and two updates.
- **Checked:** Hid a game panel with `panels hide ui/hud.rml`, ran one panel update and shut down.
  The UI reported it hidden and the settings file had no panel entry. The drag fixture at
  `source/engine/app/tests/HudPanelsTests.cpp:95-96` supplies both updates.
- **Effort:** small, in panel persistence, shell completion and the panel tests.

### 17. [bug] [medium] The content check accepts shake definitions that stop startup

- **Where:** `source/engine/app/src/Application.cpp:1826-1848,2262-2267` (`CheckContent`,
  `LoadPresentationDefinitions`, `InitRumble`) and `source/engine/app/src/Rumble.cpp:22-31,85-93`
  (`ProblemOf`, `Rumble`).
- **Now:** The checker reads the fields but skips the rules that relate them. An author who gives
  a shake a cue and duration and forgets both motor levels gets a clean check. Starting the same
  content then fails before play. This breaks the agreement with runtime loaders in
  `docs/decisions.md:2461-2465`.
- **Better:** Share the per-shake check between the constructor and the presentation check. Report
  each offending definition by name through the existing fault collector. No pad or device is needed.
  Take the cases in `source/engine/app/tests/RumbleTests.cpp:101-111` through `--check` too.
- **Checked:** With version 1, cue `station.arrival` and one second, `render_test --check` reported
  nothing wrong. The windowless shell's `InitRumble` read that file and threw
  `defs/shakes/arrival: turns neither motor`.
- **Effort:** small, in presentation validation and the app suite.

## Looked at and sound

- The debug build at `-j 5` and the app suite at `-j 4` passed through `scripts/heavy.sh`.
  Doctest reported 145 cases passed, four skipped and 6,442 assertions passed. The additional
  probes used no window. Display checks used the app suite's renderer double.
- Verified the fixes for 6–10. Screenshot destinations are retained and unsubmitted requests count
  as failures. Final step and renderer failures reach the run. Scene replacement releases console
  screens, fades retain the game's contribution and Manifest uses the shared shell actions.
- The shell and independent host agree on save bytes. The side-thread tests compare step hashes
  and delayed snapshots. The recording tests cover repeated draws, broken pipes and full disks.
