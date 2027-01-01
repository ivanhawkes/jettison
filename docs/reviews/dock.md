# Review: dock

Reviewed at `68f6fee3`, 2027-01-01, by Astra 6.3 at medium effort.

The five previous fixes hold, and the suite covers allocation, approaches and replay well.
The priority is to give the lift control of the thrusters until the pilot takes over.
Repeated neutral input can leave a ship sitting on a berth the docks have just freed.

## Findings

### 11. [bug] [medium] Neutral pilot input can cancel the lift on every step

- **Where:** `source/engine/dock/src/Docks.cpp:185-192,726-736,1151-1156,1185-1186` (`Attach`,
  `Step`, `Unclamp` and `Lift`) and `source/engine/physics/src/PhysicsWorld.cpp:1562-1576,1594-1617`
  (`SetFlightControls`, flight and physics).
- **Now:** A pilot release writes the first lift demand immediately and subsequent ones after physics.
  The next step applies commands before flight. A client sending neutral controls each step therefore
  cancels every demand. After 30 s the docks report a stall and can give the occupied berth to another
  ship. Even intermittent input changes how long the automatic lift takes.
- **Better:** Set the lift demand after steering and before flight, once per step for a pilot lift
  with no replacement destination. Keep the clearance check, stall and release after physics.
  Test with neutral commands every step and require the same lift as with no input. Keep the existing
  destination takeover cases at `source/engine/dock/tests/PadTests.cpp:742-798`.
- **Checked:** In `build/reviews/modules/dock/check.cpp`, case -1 stalled after 1,801 steps with the
  centre still 1 m above the deck. Case 0 cleared it in 160 steps. Traced command order in
  `source/engine/sim/src/SimWorld.cpp:283-294`. Manifest passes controls through at
  `../manifest/source/game/travel/src/Travel.cpp:2447`. Its client rate limits changes to 20 Hz
  (`../manifest/source/apps/client/include/manifest/client/ClientModel.h:973-974`). The full stall
  was reproduced in the engine at 60 Hz.
- **Effort:** medium, in dock system ordering, quiet steps and lift tests.

### 12. [bug] [medium] A pilot lift drifts sideways as the berth normal turns

- **Where:** `source/engine/dock/src/Docks.cpp:1178-1186,1191-1201` (`Lift` and `BerthVelocity`)
  and `source/engine/physics/src/Flight.cpp:59-91` (`ChangeOf`).
- **Now:** Lift expresses the moving point's velocity and the climb in berth axes. Flight reads
  both in vehicle axes. The two agree at release, then assist damps the ship's spin while the
  berth keeps turning. On a side berth this sends the ship away from the line above the pad.
- **Better:** Add the climb along the current berth normal to the rail velocity in frame axes.
  Subtract the flight reference velocity and rotate the result into the ship's current axes before
  scaling by maximum speed. Test a radial berth as well as one facing along the spin axis.
- **Checked:** Case -2 of `check.cpp` put the 20 m ship on the +X face of a deck on the fixture's
  wheel, 200 m from its axis. At handover it was 1.63 m along the berth from the centre line.
  `source/engine/dock/tests/ApproachTests.cpp:962-980` allows under 1 m across but uses a +Y
  normal on a wheel turning about +Y.
- **Effort:** small, in the lift calculation and turning platform test.

### 13. [tests] [medium] Three departure tests count a stall as success

- **Where:** `source/engine/dock/tests/ApproachTests.cpp:323-327,539-551,730-741` (loaded ship,
  low roof and light poles) and `source/engine/dock/src/Docks.cpp:718-724,893-922` (stall and `GiveUp`).
- **Now:** Each test waits longer than the 30 s stall limit, then checks that the ship has lost
  `Docking` and has made no unexpected contact. A ship that never starts moving can pass both checks.
  The game treats that outcome as a failed departure.
- **Better:** Check for one `BerthReleased` for this ship and no `DepartureStalled` or `LetGo`. For
  powered exits check hull clearance too. For the pilot lift check height under the roof. Count
  events from the release command onwards so previous ships in the pole test cannot satisfy it.
- **Checked:** Traced both paths through `GiveUp`. The small deck case at
  `source/engine/dock/tests/ApproachTests.cpp:466-475` distinguishes them. Manifest checks `LetGo` in
  `../manifest/source/game/travel/src/Travel.cpp:1676-1686` and in its pole test at
  `../manifest/source/game/travel/tests/TravelTests.cpp:1363-1366`.
- **Effort:** small, confined to the approach suite.

### 14. [dry] [medium] The helm and the docks measure clamp speed a step apart

- **Where:** `source/engine/dock/src/Docks.cpp:576,679,1079-1098,1191-1201` (`Step`, `InClampReach`
  and `BerthVelocity`) and `../manifest/source/apps/client/src/HelmReadout.cpp:259-283` (`ReadHelm`).
- **Now:** Both calculate the resting offset, attitude and relative velocity. Dock asks for rail
  motion from the end of the step. The helm reads the completed world and adds another step.
  On a turning deck the HUD can show a failed speed check for a velocity the clamp accepts.
- **Better:** Give dock one query for the clamp measurements at an explicit simulation time.
  Pass the step end from dock and the current clock time from the completed world in Manifest.
  Keep the cheap distance rejection before sampling rail motion in the step. Test agreement on
  either side of the speed limit with the wheel turning.
- **Checked:** `source/engine/sim/src/SimWorld.cpp:292-301` advances the clock after the systems.
  `source/engine/physics/src/PhysicsWorld.cpp:2044-2055` differences two successive rail positions.
  At Highport berth 1 on the wheel, `check.cpp` measured 0.499 and 0.501292 m/s for the same
  velocity against those two intervals. The limit is 0.5 m/s. This used engine rail calls only.
- **Effort:** medium, across dock, Manifest's helm readout and both suites.

## Looked at and sound

- The clang-debug build at `-j 5` and dock CTest at `-j 4` passed through `scripts/heavy.sh`.
  All 54 active cases and 700 assertions passed. The benchmark stayed skipped.
- Small decks now bound the exit radius. Parking checks flight components and both frames.
  Pilot destinations survive either release mode. A blocked queue skips ranking and both collision
  fixtures use the shared scratch directory.
- Powered departures under eight roof heights from 8 to 40 m all released without a stall or a
  new contact after the first step. The saved descent still reaches the pinned replay hash.
