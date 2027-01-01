# Review: app

Reviewed at `68f6fee3`, 2027-01-01, by Astra 6.3 at medium effort.

The shell has strong windowless tests for world composition, restoration and frame completion.

## Findings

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
