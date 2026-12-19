# Review: physics

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The six earlier fixes hold, with good coverage of replay, sleep and moving decks. The priority is to
recheck occupied local frames when their models change. Removing a frame can crash the next step.

## Findings

### 7. [bug] [high] Removing a runtime frame can crash the next step

**Fixed 2026-12-20.**

- **Where:** `source/engine/physics/src/PhysicsWorld.cpp:918-948,1818,1906,1958,2012`
  (`UnknownFrame`, `Origin` and `Step`), also `:1046,2473,2507` (`ForEachFrame` and `Skip`).
- **Now:** A body can use a local frame without riding its rails. When the holder goes away,
  `MakeFrames` drops its model. Only new bodies go through `UnknownFrame`. An unchanged body
  reaches `Origin` with a null model. If a start-up model takes over, physics can instead ask it
  for a place it lacks, breaking the precondition of `FrameModel::BodyAt`.
- **Better:** Check each retained local world once against the current model before computing
  motion. Name the frame and missing place in the refusal. Allow the last occupant to leave in
  the same step. Use the checked lookup for timed casts between publication and the step, and
  check the rails and origins before a clock jump calls `Skip`.
- **Checked:** In `build/reviews/modules/physics/check.cpp`, `probe frame` put a boat in jetty 1's
  local frame without `OnRails`. Destroying the island after one step gave SIGSEGV on the next.
  `source/engine/physics/tests/RunTimeFrameTests.cpp:174-219` exercises the separate rails check.
- **Effort:** medium, in frame lookup, the step and the island tests.

### 8. [bug] [high] A prediction rewind after a clock jump can reject its own save

**Fixed 2026-12-20.**

- **Where:** `source/engine/physics/src/PhysicsWorld.cpp:1824-1825,2527,2616-2625` (`Step`, `Save`,
  `Prepare`), `source/engine/sim/src/Predictor.cpp:17-22,41` and
  `../manifest/source/apps/client/src/Prediction.cpp:88-94,124-133,284-290` (`Take`, `Step`, `Join`).
- **Now:** Rejoining at another step changes the clock immediately. Physics moves existing local
  frames at the next step. The predictor saves first, pairing the new time with the old origins.
  Correcting that step throws if a platform moved more than a millimetre. The predictor has
  already removed the history it was going to replay.
- **Better:** Rebase the occupied worlds and their rails as part of the clock change, before the
  first prediction save. Reuse the placement work in `Skip` and keep the load tolerance. Test a
  jump in each direction, saving and loading immediately and correcting the first predicted step.
- **Checked:** Scratch `probe jump` stepped the island once, called `StartAt(61)`, ran one predictor
  step and corrected step 61. Load refused jetty 1 at 50.00833 m because it expected 50.50833 m.
  The room test steps immediately after the jump. I did not run the Manifest client.
- **Effort:** medium, across the simulation clock change, physics and prediction tests.

### 9. [bug] [medium] Removing a kinematic body's velocity aborts the next step

**Fixed 2026-12-20.**

- **Where:** `source/engine/physics/src/PhysicsWorld.cpp:1862-1863,2356,2502` (`Step` and `Skip`),
  `source/engine/physics/include/jettison/physics/Components.h:89-96` (`Velocity`).
- **Now:** Physics promises to supply a missing velocity. A kinematic body keeps its record when
  that component goes away. Both write paths assume the component still exists and ask EnTT for
  a missing entry. A dynamic body or a character already recovers from the same change.
- **Better:** Write through `velocityOf(entity)` in the step and `get_or_emplace<Velocity>` in the
  skip. Remove the component from a moving plate after it settles into quiet steps. Check both
  paths restore the implied velocity and give identical saves.
- **Checked:** Scratch `probe velocity` removed only the moored boat's velocity after one step.
  The next step aborted in EnTT's `sparse_set.hpp:721`. Traced the skip in source.
- **Effort:** small, in the two writes and the room tests.

### 10. [bug] [medium] The cursor can pick a mesh through its back face

**Fixed 2026-12-20.**

- **Where:** `source/engine/physics/src/Shapes.cpp:231-238` (`CastRayOnShape`),
  `source/engine/physics/src/SnapshotPicker.cpp:172-173` and
  `source/engine/physics/src/PhysicsWorld.cpp:704` (`RayBodies::AddHit`).
- **Now:** Snapshot and shape-only rays use Jolt's two-sided mesh test. The simulation ignores
  back faces. A click from behind a panel can select it while the same ray in a command reaches
  the body beyond. Both public casts promise passage out of a mesh in
  `source/engine/physics/include/jettison/physics/PhysicsWorld.h:392,424`.
- **Better:** Use the collector overload with the live ray's settings for the shared shape test.
  Cast from both sides of a triangle with a box behind it and compare all three paths.
- **Checked:** Scratch `probe ray` hit from the front on all three paths. From behind only the
  live ray missed. Read pinned Jolt's `Jolt/Physics/Collision/Shape/MeshShape.cpp:696-736,797`
  and `Jolt/Physics/Collision/RayCast.h:78`.
- **Effort:** small, in shape queries and the picking tests.

### 11. [speed] [medium] Loading a busy world checks body identifiers quadratically

**Fixed 2026-12-20.**

- **Where:** `source/engine/physics/src/PhysicsWorld.cpp:2664,2682-2685` (`Prepare`) and
  `source/engine/physics/src/FrameWorld.cpp:116-125` (`RestoreIdentifiers`).
- **Now:** Each index scans all earlier ones. At the default capacity of 8,192 bodies in one
  world that visits 33,550,336 entries. Restoration then allocates a set node for every index
  and erases every occupied one. A full world keeps none of those nodes.
- **Better:** Mark occupied indices in a byte vector sized to the sequence table. Reject a second
  mark and pass the marks and body count to restoration. Insert only free indices in ascending
  order with an end hint. Test a save with gaps and check which identifier the next body gets.
- **Checked:** Counted visits for distinct indices from the loop bounds. No timing taken.
  `source/engine/physics/src/FrameWorld.cpp:84-100` takes the lowest free index.
- **Effort:** small, in the private frame interface, loader and replay tests.

## Looked at and sound

- The clang-debug build and physics suite passed through `scripts/heavy.sh` with CTest at `-j 24`.
  All 81 cases and 15,090 assertions passed. The scratch probes ran separately.
- Continuous hulls are checked on creation and load. Steering applies the local frame and group
  to both sweeps. Distant sphere picks agree with live casts out to 40 km.
- The accelerating deck, sleeping stack and refused rail placement cases pass. A later service
  refusing a load leaves the placement time intact.
- The suite compares hashes and contacts across thread counts and checks quiet skips against
  20,000 ordinary steps. Rebuilding without Jolt's warm start follows the settled save decision.
