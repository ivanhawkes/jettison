# Review: physics

Reviewed at `f33d7c6f`, 2026-12-09, by Sol at high effort.

The replay, save and quiet-step tests give the module a solid base. The most urgent change is to check
whether a continuous body can be swept before making it. A cooked vehicle hull with a flat part can
currently abort on its first physics step.

## Findings

### 1. [bug] [high] A flat collision hull part can abort a continuous body's first step

**Fixed 2026-12-09.**

- **Where:** `source/engine/physics/src/PhysicsWorld.cpp:219` and `:356`, `Unmakeable` and `MakeSettings`.
  `source/tools/collision/Bake.cpp:136-161`, `CollisionShape`.
- **Now:** The baker accepts a planar convex hull, and a compound can contain one alongside a solid hull.
  Physics checks for meshes and positive mass, then enables Jolt's `LinearCast` for a continuous dynamic
  body. Jolt takes the smallest inner radius of the compound's parts. A planar part gives it zero, which
  asserts in the debug solver even if the rest of the hull is solid. Manifest enables continuous motion
  for starter ships at `../manifest/source/game/travel/src/Travel.cpp:1257-1260`. The baking decision in
  `docs/decisions.md:148-163` permits convex parts for dynamic bodies. The sweep has a further requirement.
- **Better:** Check the built shape's `GetInnerRadius()` in `Unmakeable` for continuous dynamic bodies.
  Report the entity and shape, and tell the author that each collision hull needs thickness for a
  continuous vehicle. The same check then serves fresh bodies and saves. Keep flat parts usable for
  shapes that do not need continuous motion, and explain the restriction in the collision authoring docs.
- **Checked:** The scratch `continuous` case used `ConvexHullPoints` on a rectangular panel, wrote and
  read the collision file, and defined the two-part shape successfully. Stepping it at 5 m/s aborted at
  pinned Jolt's `Jolt/Physics/PhysicsSystem.cpp:1661`. The radius comes from `CompoundShape.h:339-341`
  and `ConvexHullShape.cpp:348-351` in that checkout.
- **Effort:** small. One check and a regression case with a solid hull and a planar part.

### 2. [bug] [medium] Shape-guided docking can stop for bodies the ship would pass through

**Fixed 2026-12-09.**

- **Where:** `source/engine/physics/src/PhysicsWorld.cpp:548-563` and `:771-780`, `CastBodies` and
  `ForEachFrame`. `source/engine/ai/src/Steering.cpp:393-424`, `Steering::ShapeLimited`.
- **Now:** The generic sweep searches every local frame and its body filter knows only about sensors and
  the ignored entity. Steering passes the vehicle's layer, but its precise sweep still brakes for bodies
  in other local frames and for bodies in its own collision group. The sphere-based steering pass
  excludes both at `Steering.cpp:550-558`. Docking uses the sweep for the approach and descent
  (`source/engine/dock/src/Docks.cpp:800-805` and `:825-837`). The collision rules are settled in
  `docs/decisions.md:85-92` and `:128-140`.
- **Better:** Give the sweep optional local-frame and group filters. An absent local-frame filter searches
  the whole frame, and an explicitly empty name selects its own Jolt world. Build the filters for both
  steering sweeps from the vehicle's current components. Apply them before choosing the nearest hit so a
  real obstruction behind an excluded body still counts.
- **Checked:** The scratch `steer` case ran the engine's steering and flight systems. After 15 s the
  clear control reached its target at z = -20 m. One box at z = -8 m in another local frame or in the
  ship's group stopped it at z = -4 m in both runs. In the scratch `query` case a driven body went
  through both excluded bodies, and the same sweep reported both.
- **Effort:** medium. Physics query options and filters, steering, and a shape-guided approach regression.

### 3. [bug] [medium] A stationary walker slides on a deck accelerating with gravity

**Fixed 2026-12-09.**

- **Where:** `source/engine/physics/src/PhysicsWorld.cpp:1765-1778` and `:1812-1826`,
  `PhysicsWorld::Step`. `source/engine/physics/src/Characters.cpp:195-220`, `Walker::Walk`.
- **Now:** The frame's change of velocity is taken off a character's carried velocity. On the ground,
  `Walk` replaces that velocity with the ground's plus the controls, then adds the full frame-model
  gravity. This drops the frame correction. Jolt also receives the full gravity for the weight the
  character presses on a dynamic support. Bodies on the same deck already use the frame's change of
  velocity when applying gravity. The constant-speed deck in
  `source/engine/physics/tests/CharacterTests.cpp:58-82` cannot exercise the difference.
- **Better:** Derive the frame-relative acceleration from gravity and the frame motion. Apply it after
  choosing ground or carried velocity, and give it to Jolt for the supporting impulse. Share the
  frame-motion calculation with the rigid-body path and preserve its rounding order. Test a stationary
  passenger and a jump on an accelerating deck, including continuation after a save.
- **Checked:** In scratch `walk`, the deck and the horizontal component of gravity both accelerated at
  3 m/s², with Earth-like gravity down. In ten seconds a grounded character with idle controls slid
  0.50 m and reported 0.05 m/s locomotion. A crate on the same deck stayed within 2 µm along that axis.
- **Effort:** medium. The step's frame motion and walking paths, with an extension to the deck fixture.

### 4. [bug] [medium] Gravity wakes settled bodies and moving their support can leave stale contacts

**Fixed 2026-12-09.**

- **Where:** `source/engine/physics/src/PhysicsWorld.cpp:1703-1713`, `:1765-1778` and `:1901-1920`,
  `PhysicsWorld::Step`.
- **Now:** Frame gravity uses Jolt's `AddLinearVelocity`, which activates an asleep body when the new
  velocity is non-zero beyond Jolt's tolerance. A crate on an ordinary floor falls asleep and is woken
  by gravity in the next step, so the solver keeps working a settled island. In a frame without gravity,
  moving a static support updates its bounds without waking the sleeper. The contact code then keeps
  the pair because both bodies are inactive, even after their shapes separate. This defeats the public
  sleep and contact contracts in `source/engine/physics/include/jettison/physics/PhysicsWorld.h:222-229`
  and `:335-340`. The room stack just checks position and contact at four seconds
  (`source/engine/physics/tests/RoomTests.cpp:150-164`).
- **Better:** Apply unchanged gravity to awake bodies, as Jolt does in its own gravity job. Give
  sleepers explicit wake conditions for changed support and changed effective acceleration. Wake dynamic
  bodies affected by a moved static body's old or new bounds, and let the next contact pass retire
  separated pairs. Cover rest under constant gravity and moving a static support in a zero-gravity frame.
- **Checked:** In scratch `sleep`, a settled crate was asleep at the end of 20 of 600 steps, changing
  sleep state 40 times. In `move`, a crate still reported touching a floor 120 steps after the floor
  was moved 10 m away, with no end event and an overlap query confirming the floor had left the area.
  Read Jolt's `Jolt/Physics/Body/BodyInterface.cpp:388-410` and `:624-637` in the pinned checkout.
- **Effort:** medium. The wake conditions and regression cases for sleeping contacts and gravity.

### 5. [bug] [medium] A distant cursor ray can select a sphere it misses

**Fixed 2026-12-09.**

- **Where:** `source/engine/physics/src/SnapshotPicker.cpp:177-191`, `SnapshotPicker::CastRay`;
  `source/engine/physics/src/Shapes.cpp:193-203`, `Detail::CastRayOnShape`.
- **Now:** Transforming into the body's axes keeps the model small, but the ray still starts kilometres
  from it and retains the shell's full 50 km reach (`source/engine/app/src/Application.cpp:189,2644`).
  Jolt's sphere test subtracts large single-precision terms in its quadratic. The snapshot picker can
  select and highlight a body outside the cursor ray, and both ray paths can report a point inside the
  sphere instead of at the surface. The simulation ray's broad phase rejects the outside rays tested.
- **Better:** Intersect the ray with a conservative shape bound in double precision before narrowing
  it. Cast a short segment near the shape through Jolt, then add the entry distance back in double.
  Preserve distance zero for a ray that begins inside. Use the same precision boundary for the live
  cast's narrow phase so a rule and the cursor agree about the point.
- **Checked:** Scratch `rays` tested a sphere of radius 1 m with the shell's 50 km reach. From 5 km,
  all 50 rays passing 1.01 to 1.50 m from the centre falsely picked it, while the live cast missed all
  50. For rays through the sphere the pick distance was off by up to 1.00 m. Read pinned Jolt's
  `Jolt/Geometry/RaySphere.h:17-32`.
- **Effort:** medium. The shared ray/shape boundary, the live cast adapter and a distance regression.

### 6. [resilience] [medium] A refused physics step can leave the rails ahead of the clock

**Fixed 2026-12-09.**

- **Where:** `source/engine/physics/src/PhysicsWorld.cpp:1446-1470`, `:1546-1555` and `:1578-1622`,
  `PhysicsWorld::Step`. `source/engine/physics/src/PhysicsWorld.cpp:2090-2101`, `Load`.
- **Now:** The step publishes `PlacedAt` before checking capacity or bodies. It also writes the
  end-of-step rail transforms into EnTT before checking whether Jolt can use all the placements and
  velocities. A refused step can therefore leave the rails on a tick the clock never reached, contrary
  to `docs/physics.md:551-554`. The tests for refusal observe a body off rails. Load has the same
  premature publication problem in reverse, clearing `PlacedAt` before a load commits.
- **Better:** Prepare rail transforms in the step's existing placement list and validate the poses
  the step will actually use, including the start pose for a newly made kinematic body on rails. Apply
  the placements only after the checks, and publish `PlacedAt` once the step has finished. Move the
  load reset into the commit, as the sim review's first finding also proposes.
- **Checked:** Scratch `refuse` gave a box a zero rotation after a successful step. The next step threw,
  the clock stayed at 1/60 s, the rail moved to its 2/60 s position, `PlacedAt` said 2/60 s, and the
  saved bytes changed. A valid save naming a shape missing from the receiving world was refused and
  cleared that world's `PlacedAt`.
- **Effort:** medium for preparing and applying the step's placements. The load reset is a small edit.

## Looked at and sound

- The `clang-debug` build and `physics` suite passed through `scripts/heavy.sh`. The scratch cases are
  in `build/reviews/modules/physics/probe.cpp`, with results in `probe.log`.
- The suite checks replay hashes, collision-file round trips, and equal hashes and contact events on
  0, 1, 3 and 8 extra Jolt threads. The callback's comparison also orders signed zero by bits.
- The quiet-step fixture compares saves over 20,000 steps and checks continued play after dynamic bodies
  arrive. The character fixture checks byte-identical continuation on a constant-speed turning deck.
- Rebuilding bodies and contact records on load follows the decision to omit Jolt's warm-start state.
  The replay suite compares the continuing worlds within the documented tolerance and checks identical
  results for two loads of the same save.
