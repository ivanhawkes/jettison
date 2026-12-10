# Review: dock

Reviewed at `8f4b41d4`, 2026-12-09, by Sol at high effort.

The suite covers berth selection, contact-free approaches and save continuation well. The most urgent
change is to make command handlers share the step's checks for platforms and vehicles that have gone.

## Findings

### 1. [bug] [high] Releasing a reservation after platform removal aborts the simulation

**Fixed 2026-12-10.**

- **Where:** `source/engine/dock/src/Docks.cpp:431-455` (`Release`), `:476-509` (`Step`),
  `:668-697` (`Serve`, `Ranked`).
- **Now:** Commands can run before the dock step cleans up a vanished platform or a vehicle that has
  left its frame. Releasing a reservation or queue place gives it up safely, then calls `Serve`
  on the vanished platform. `Ranked` reads the missing `Platform` component and asserts. Without
  a release command, the step frees orphaned berths but leaves them on rails in saves and snapshots.
  If the platform survives and a waiter has changed local frame, serving from a release can give
  the berth to that waiter, only for the step to take it away. This bypasses the cleanup promised
  by `docs/docks.md:287-297`.
- **Better:** Share the platform and queue validity checks between the commands and the dock step.
  Finish cleanup when a platform has gone, including removing its berth entities, before doing any
  further work for it. Only pass live, still-eligible waiters to the rank rule, preserving request
  order for ties. Use the same checks when deciding whether the dock step can be skipped.
- **Checked:** Scratch `remove-release` hit EnTT's missing-component assertion in a debug build.
  `remove` cleared the vehicle's docking and left the berth entity. In `queue`, a waiter that had
  left the platform's local frame received a grant before the next valid waiter received one.
- **Effort:** medium, in release and queue service, platform cleanup and quiet-step tests.

### 2. [bug] [high] An unrelated steering destination can free a berth under a vehicle

**Fixed 2026-12-10.**

- **Where:** `source/engine/dock/src/Docks.cpp:538-588` (`Step`), `:722-748` (`GiveUp`), and
  `source/engine/ai/src/Steering.cpp:339-348` (the `SetDestination` handler).
- **Now:** The dock treats any `Ai::Destination` on a departing vehicle as its own. If the game
  or an authorised pilot gives it a new point nearby, satisfying that destination's arrival
  tolerance frees the berth while the vehicle is still on it. The same assumption clears a waiting
  vehicle's destination and controls when it withdraws from the queue, although the dock never flew it.
  This breaks the berth-clear requirement in `docs/docks.md:274-279`.
- **Better:** Track which destination the dock installed and act on arrival or clear the destination
  only while the dock owns it. A queue withdrawal should just remove the queue entry. Check the
  departing vehicle's physical clearance before returning its berth to the queue, including after
  a steering handover. Cover both cases through public commands.
- **Checked:** In scratch `replace`, a point set 2 m above the parked vehicle after `ReleaseBerth`
  freed the berth with the vehicle still within 1 cm of where it parked. In `cancel`, withdrawing
  a default request erased the holding destination the vehicle had before asking.
- **Effort:** medium, in dock and steering ownership, saved state if the ownership is stored, and tests.

### 3. [bug] [medium] Docking and lift-off lose the motion of a rotating berth

**Fixed 2026-12-10.**

- **Where:** `source/engine/dock/src/Docks.cpp:900-915` (`InClampReach`), `:945-986`
  (`Unclamp`, `Lift`), and `source/engine/physics/include/jettison/physics/Components.h:120-128`
  (the local frame moves with its body and keeps its axes).
- **Now:** The clamp measures speed against the platform's local origin, though a berth away
  from that origin moves as the platform turns. At release, zeroing the ship's velocity drops
  that berth's tangential motion. The lift then asks for upward thrust relative to the platform
  centre, letting the berth move sideways under the ship. That breaks the straight lift in
  `docs/docks.md:280-284`. The same missing reference motion affects steering onto the berth
  (`docs/reviews/ai.md`, finding 3).
- **Better:** Share a fixed-step calculation of a point's motion on rails with physics and
  steering. Measure clamp speed relative to the resting point, carry its velocity into the
  dynamic body on release, and fly the lift along the moving berth normal. Test a rotating
  deck with a berth away from its centre as well as the translating deck already in the suite.
- **Checked:** In scratch `turn`, a berth 200 m out on a deck turning at 0.025 rad/s refused a ship
  matching its 5 m/s tangential speed while 0.25 m above rest. The stationary control clamped.
  On release the parked ship's speed fell from 5 m/s to zero, and it was 13.3 m across from the
  berth at pilot handover.
- **Effort:** medium, across rail motion, dock and steering, with shared rotating-deck regression cases.

### 4. [resilience] [medium] A blocked departure has no way to hand the ship back

**Fixed 2026-12-10.** As the developer settled it: stalled after `kStallSeconds` without progress,
the vehicle is let go with a `DepartureStalled` and the berth given up; the handover is the game's.

- **Where:** `source/engine/dock/src/Docks.cpp:458-462` (`Release`), `:575-588` (`Step`), and
  `../manifest/source/game/travel/src/Travel.cpp:752-766` (`Advance`).
- **Now:** An obstruction can bring a departing ship to a halt. The dock keeps steering it to
  the same target and refuses a second release even if the game asks for a pilot-mode lift. The berth
  stays held and Manifest's journey stays `Departing` while the obstruction remains.
- **Better:** Give the game a stall event and a way to take over a leaving vehicle's controls.
  Keep the berth reserved until the vehicle physically clears it, and let a game retry powered
  departure after the obstruction moves. Add a regression that holds the berth while stalled and
  exercises a handover and subsequent clearance.
- **Checked:** In scratch `blocked`, a cargo hoist on the station's rails stopped departure for
  120 simulated seconds with the berth held. A manual release request returned
  `reason.dock.already_leaving`. Removing the hoist let departure finish.
- **Effort:** medium, in the departure state and events, with Manifest's journey handling as a consumer.

### 5. [simplify] [medium] A lift recalculates fixed berth geometry up to four times per step

**Fixed 2026-12-10.**

- **Where:** `source/engine/dock/src/Docks.cpp:964-1029` (`Lift`, `Lifted`, `CoveredHeight`),
  `source/engine/dock/src/Definitions.cpp:136-156` (`Headroom`) and `:305-315` (`CheckLayout`).
- **Now:** The cover over a berth depends entirely on the layout and berth class. Layout validation
  computes it and discards it. On each step of a covered lift, the completion check and the speed
  calculation each ask for the same headroom twice. Every call allocates a combined box list
  and runs 40 bisection rounds, each testing the column over the berth against the boxes.
- **Better:** Keep the computed headroom per berth in the loaded layout's runtime data. Have the
  lift compute its target height and progress once per step and use both to decide when to hand
  over and what speed to ask for. The geometry is derived from the definitions at start-up.
- **Checked:** Read both lift paths and measured `Headroom` alone in scratch `headroom`.
  A deck and one cover averaged 8.7 microseconds per call in this debug build.
- **Effort:** small, in layout preparation and the lift helpers, with the existing covered-lift tests.

## Looked at and sound

- The `clang-debug` build and dock CTest suite passed through `scripts/heavy.sh`. The scratch probes
  and their results are under `build/reviews/modules/dock/`.
- Read the rank, feature and display-berth rules against allocation and Manifest's callers. The suite
  exercises ties, feature-specific queues and a smaller vehicle passing one that cannot use the free berth.
- The approach suite checks contact-free flight from several directions, a pinned replay hash and
  continuation after loading during descent and after clamping. The known low-cover arrival gap is
  recorded in J61. Clamps use the real hull where one is supplied, including the open jaw on the test keel.
