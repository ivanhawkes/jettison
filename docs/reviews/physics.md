# Review: physics

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All five fixes from the last review hold. The priority is to read tyre grip from the body the ray
actually hit. Removing ground under a vehicle currently aborts the next step.

## Findings

### 12. [bug] [high] Removing a body under a wheel can abort the next step

**Fixed 2026-12-31.**

- **Where:** `source/engine/physics/src/Wheels.cpp:62-89,223-237,360` (`Under`, `GripOn`, `MeetGround`)
  and `source/engine/physics/src/PhysicsWorld.cpp:2274-2297,2577-2592` (`Step`).
- **Now:** Wheels run before physics removes old bodies. A ray sees the last step's ground, but
  grip looks up its shape with `registry.get<Body>` in the current world. The entity or component
  can already be gone. A replacement shape can also give the tyre the wrong surface for the
  part and square it hit.
- **Better:** Resolve the surface from the physics record that supplied the hit. Keep that lookup
  beside the cast so wheels need no second lookup in the registry. Preserve the last-step rule in
  `source/engine/physics/include/jettison/physics/PhysicsWorld.h:506-510`. Test removal and a change
  from tar to ice between steps, checking which step first uses the new grip.
- **Checked:** In `build/reviews/modules/physics/dec31.cpp`, `wheel` ran the keeper fixture's cart
  for three steps, destroyed the ground entity and stepped once. EnTT aborted at
  `sparse_set.hpp:721`. The ground sample attaches both systems in
  `source/samples/ground/src/Ground.cpp:156-158` and `source/samples/ground/src/GroundGame.cpp:338`.
- **Effort:** small, in the cast and wheel code and the wheels suite.

### 13. [resilience] [medium] A step waiting for a failed terrain read misses its retry

- **Where:** `source/engine/physics/src/Pieces.cpp:95-110,136-173,216` (`Begin`, `Read`, both
  `Need` overloads and `Want`) and `source/engine/physics/src/Keepers.cpp:228-239` (`Hold`).
- **Now:** If the background read has already failed, `Begin` gives the step a fresh attempt.
  If the same read fails while the step waits, the step rethrows immediately. A transient error
  can therefore end the run and block saving according to which thread got there first.
  This breaks the retry promise in `docs/physics.md:175-178`.
- **Better:** Track who claimed the read. After waiting, give a failed background attempt one
  foreground attempt, shared by all requests for that piece. Use the same rule for a single read
  and a batch. Publish replacements on the stepping thread and preserve batch error order.
- **Checked:** Scratch `dec31 retry` started a read with `ExpectKeeper` and failed only the first
  call while the step waited. The reader ran once and `PartWay()` was true. The test at
  `source/engine/physics/tests/KeeperTests.cpp:744-774` keeps the fault until after a reload.
  Test both completion orders with a controlled reader and compare the resulting saves.
- **Effort:** medium, in piece loading and keeper tests.

### 14. [bug] [medium] Restoring sleep discards a stopped body's new velocity

- **Where:** `source/engine/physics/src/PhysicsWorld.cpp:1164-1168,2600-2613,2649-2650,2775-2781`
  (`Rest` and `Step`) and `source/engine/physics/src/Keepers.cpp:289-297` (`Release`).
- **Now:** A game can give a stopped crate a new velocity. If it slept before stopping, physics
  makes it with that velocity and immediately deactivates it. Jolt clears both velocities.
  The record still matches the game's write, so the step skips applying it and writes zero back.
  Release also checks the distance it may travel using only the old velocity.
- **Better:** Choose the velocity once for both the reach check and recreation. Restore sleep only
  when the resulting linear and angular velocities are zero. Keep the existing group contact rule.
- **Checked:** Scratch `dec31 sleep` let a crate settle for 180 steps, moved the keeper away, gave
  the stopped crate 6 m/s and brought the keeper back. After two steps it was released, asleep
  and moving at 0 m/s. Pinned Jolt clears both values in `Jolt/Physics/Body/BodyManager.cpp:558-561`.
  `source/engine/physics/tests/KeeperTests.cpp:347-392` tests the override and sleep separately.
- **Effort:** small, in release, body creation and the sleeping stack test.

### 15. [speed] [medium] Navigation builds each compound's collision parts twice

- **Where:** `source/engine/physics/src/Shapes.cpp:66-96,342-361` (`SurfaceTriangles`, `BuildCentred`)
  and `source/tools/navigation/NavigationBake.cpp:462-470,708-721` (`AddSolid` and its cluster loop).
- **Now:** Building the compound validates and builds every part. The triangle walk keeps that
  compound alive but starts again from each definition, repeating even the checks and restoration
  of cooked meshes. Each enclosing compound adds another build per leaf. A navigation piece can
  read its own cluster and eight neighbours this way.
- **Better:** Keep the whole build for validation. Pass its built children alongside the definitions
  to a private triangle walk, carrying placement and inherited surface down and appending to one
  output vector. Handle Jolt's single-child shortcut explicitly.
- **Checked:** Counted two builds per direct leaf and three for the nested box and ball in
  `source/engine/physics/tests/CollisionFileTests.cpp:150-215`. No timing taken. Pinned Jolt exposes
  `GetSubShape` in `Jolt/Physics/Collision/Shape/CompoundShape.h:257` and collapses one child in
  `StaticCompoundShape.cpp:33-56`. Compare triangle order, solid numbers and surfaces before and after.
- **Effort:** medium, confined to shape extraction and its tests.

## Looked at and sound

- The clang-debug build at `-j 5` and physics suite at `-j 4` passed through `scripts/heavy.sh`.
  The three scratch cases ran separately through the same wrapper.
- Retained local frames are checked again when models change. Clock jumps rebase occupied worlds
  before prediction saves. Both step and skip replace a missing kinematic velocity.
- Shape and snapshot rays now use the live ray's back-face settings. Loading marks occupied body
  indices once and restores the gaps in order.
- The replay tests distinguish two loads of one save from uninterrupted contact solving. Losing
  Jolt's contact impulses on load remains the settled decision.
