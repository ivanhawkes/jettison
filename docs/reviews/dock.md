# Review: dock

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The five earlier fixes are present, and the suite covers replay and moving platforms well.
The priority is to check physical clearance before serving the next vehicle. A shuttle can give
up its berth on the first step of an ordinary powered departure.

## Findings

### 6. [bug] [high] A powered departure can free the berth while the hull is still on it

**Fixed 2026-12-20.**

- **Where:** `source/engine/dock/src/Docks.cpp:713,1011,1039,1280-1291` (`Step`, `FlyUp`, `AboveHeight`)
  and `source/engine/ai/src/Steering.cpp:763-768` (arrival).
- **Now:** The docks give up the berth on arrival within 20 m of the exit. On a small deck with
  close steering clearance, that sphere includes the parked position. Steering reports arrival
  before the first movement and the docks stop steering and free the berth after a few millimetres.
  This breaks the clearance rule in `docs/docks.md:306-311`.
- **Better:** Bound the arrival radius by the distance from the exit to the platform's bounding
  sphere, allowing for the hull. Check the actual position after physics before giving up the berth.
  Apply this to covered exits too. Keep the separate stall rule. Queue a second shuttle and check
  that it gets the berth only after the first clears the sphere.
- **Checked:** `build/reviews/modules/dock/check20.cpp`, mode `tiny`, used the fixture shuttle on an
  8 × 2 × 10 m deck with a skiff berth and zero steering clearance. After one step the centre was
  0.904167 m above the deck, up from 0.9 m. One `BerthReleased` fired and the destination was gone.
- **Effort:** small, in departure steering, the leaving stage and approach tests.

### 7. [bug] [medium] Parking accepts vehicles that cannot stay docked or lift off

**Fixed 2026-12-20.**

- **Where:** `source/engine/dock/src/Docks.cpp:341-362,392-400,601-606,1130-1150` (`Park`, `Request`,
  `Step`, `Lift`) and `source/engine/dock/include/jettison/dock/Docks.h:471-474` (parking contract).
- **Now:** Parking checks the frame but skips the local frame and flight components. The next step
  undoes a successful park in a different local frame. A ship without handling stays parked until
  a pilot releases it, when the lift reads a missing component and aborts the debug build.
- **Better:** Share the dynamic body, transform, handling, controls and frame checks with requests
  before changing either entity. Keep allowing the clamp to supply velocity. Throw the documented
  exception on failure and test that the berth stays free and any previous `LetGo` survives.
- **Checked:** In `local` I removed only the skiff's local frame before parking. It lost its berth
  on step one. In `handling` I removed only handling. Parking and stepping succeeded, then
  `ReleaseBerth` with `fly=false` hit EnTT's missing-component assertion at `sparse_set.hpp:721`.
  Manifest supplies both in `../manifest/source/game/travel/src/Travel.cpp:2279-2289` (`Fleet::Embody`).
- **Effort:** small, in parking, request validation and pad tests.

### 8. [bug] [medium] A pilot's destination can be mistaken for a dock order or erased during lift

**Fixed 2026-12-20.**

- **Where:** `source/engine/dock/src/Docks.cpp:108-114,705-714,886-889,1131` (`DocksDestination`,
  `Step`, `GiveUp`, `Lift`) and `source/engine/ai/src/Steering.cpp:416-428` (`SetDestination`).
- **Now:** On powered departure any point relative to the berth counts as the docks' own exit.
  A pilot asking to hover just over the berth loses the destination and frees the berth. Using
  the platform as reference works, as the earlier fix intended. During a thruster lift even that
  platform-relative destination is unconditionally removed, contrary to `docs/docks.md:157-160`.
- **Better:** Mark destinations installed by the docks, preserving ownership through saves and
  clearing it on `SetDestination`. Handle a replacement before either departure mode writes controls.
  Leave it in place and use `Cleared` for the handover. Test both references and both release modes.
- **Checked:** In `same` and `other` I asked for the same point 3 m above Highport berth 1, relative
  to the berth and platform respectively. Only the first freed the berth at 0.904167 m. In `lift`
  the platform-relative destination disappeared in one step. All three used public commands.
- **Effort:** medium, across dock, AI, saved steering state and handover tests.

### 9. [speed] [medium] The step ranks the whole queue even when nobody can take a berth

**Fixed 2026-12-20.**

- **Where:** `source/engine/dock/src/Docks.cpp:720-727,806-840` (`Step`, `Serve`, `Ranked`) and
  `../manifest/source/game/travel/src/Travel.cpp:137-155` (`Rank`).
- **Now:** Every active step copies and ranks every waiting vehicle before looking for a free berth.
  For each honoured booking Manifest scans the queue again. A long wait can therefore cost quadratic
  work every step while unrelated traffic keeps physics active.
- **Better:** Before serving from the step, check whether any waiter can use a free berth, as
  `QuietFrom` does at `Docks.cpp:757-761`. Share that check and skip ranking when none can.
  Keep ranking for a new request's reported place and recompute it when a grant is possible.
- **Checked:** In `rank`, 20 skiffs asked for Highport's two dry docks. After the grants I reset a
  counting rank callback. The 18 waiters caused 1,080 calls in 60 steps with neither berth free.
  This counts calls. I did not time Manifest.
- **Effort:** small, in queue service and the ranked queue test.

### 10. [dry] [medium] Two collision fixtures duplicate the shared scratch directory and file writer

**Fixed 2026-12-20.**

- **Where:** `source/engine/dock/tests/DefinitionTests.cpp:288-315,353` (collision files),
  `source/engine/dock/tests/ClampTests.cpp:53-66,81-84` (`Pods`) and
  `source/test/support/src/Scratch.cpp:16-61` (`Test::Scratch`).
- **Now:** Both fixtures build process-specific paths, manage directories and write unchecked streams.
  A write failure surfaces later as a loading error. The definition test can miss cleanup on an
  early exit, and the clamp fixture calls throwing filesystem cleanup in its destructor.
- **Better:** Use a local `Test::Scratch` in each setup, write YAML and collision bytes with `Put`
  and mount `Directory()`. The clamp fixture finishes reading in its constructor, so its directory
  member and destructor can go.
- **Checked:** Read both fixtures and the shared text and byte overloads. They create parents,
  check the flush and name the file on failure. Dock already links test support at
  `source/engine/dock/CMakeLists.txt:23`.
- **Effort:** small, confined to the two suites.

## Looked at and sound

- The clang-debug build and dock CTest suite passed through `scripts/heavy.sh` with CTest at
  `-j 24`. All 49 active cases and 629 assertions passed. The opt-in benchmark stayed skipped.
- Platform removal destroys orphan berths. Commands skip departed waiters and queue withdrawal
  preserves steering. Rank ties retain request order and display berths stay out of allocation.
- Turning-deck clamping and lift carry rail motion. Layout checks supply cached headroom. The low
  roof departure probe produced a release without a stall. J61 already covers low roof arrivals.
- The saved stall marker survives refusal and clears on admission. Manifest reads it in `Advance`.
  The descent replay matches its pinned hash and a loaded clamped vehicle can leave again.
