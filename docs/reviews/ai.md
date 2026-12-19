# Review: ai

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The four earlier fixes hold. The priority is to include forward thrust when working out how far
a vehicle needs to stop. A ship flying astern hit another ship 300 m beyond its destination.

## Findings

### 5. [bug] [high] Steering overestimates braking when forward thrust is weakest

**Fixed 2026-12-20.**

- **Where:** `source/engine/ai/src/Steering.cpp:246-252,643-645` (`BrakingAcceleration`, `Step`)
  and `source/engine/physics/src/Flight.cpp:69-83` (`ChangeOf`).
- **Now:** Steering takes half the least of reverse, lateral and vertical thrust. A ship flying
  astern with a fixed facing needs forward thrust to stop. With forward at 2 m/s² and the others
  at 15, steering counts on 7.5 m/s². Both the search for obstacles and the approach start braking
  too late. This breaks the weakest thruster rule in `docs/decisions.md:288-293`.
- **Better:** Include `Physics::Capability(handling.forward)` in the minimum. Test the flight below
  with a fixed facing, checking arrival, maximum overshoot and contacts.
- **Checked:** In `build/reviews/modules/ai/check.cpp` a shuttle faced −Z and flew 500 m along +Z
  at up to 60 m/s. After 20 s it had travelled 893.5 m and was still doing 32.7 m/s. Adding a
  stationary shuttle at 800 m gave one collision. Default handling has its strongest thrust forward.
- **Effort:** small, in steering and its suite. Check the shared lift calculation in
  `source/engine/dock/src/Docks.cpp:1140` too.

### 6. [bug] [medium] Backing away from a shape bypasses the speed and traffic limits

**Fixed 2026-12-20.**

- **Where:** `source/engine/ai/src/Steering.cpp:498-509,755-773` (`ShapeLimited` and `Step`).
- **Now:** After `Brake` settles the demand, a hit inside the clearance reverses it at the full
  clearance deficit per second. The rear sweep only checks whether the other hull is already
  inside the clearance. A vehicle just outside it can receive a much faster approach than the
  braking rule allows. The destination speed can be exceeded too.
- **Better:** Bound the retreat along the swept line by the available rear stopping distance,
  the other vehicles' closing limits and both speed caps. Allow a partial retreat or a hold when
  the full retreat will not fit. If the direction changes, sweep the new direction before flying it.
- **Checked:** The scratch fixture put a shuttle 5 m off the station with 20 m clearance and
  another shuttle 34 m behind centre to centre. On a 2 m/s approach the controls demanded
  14.997 m/s backwards. The rear sphere allowed about 0.66 m/s. This measures demand, not impact.
- **Effort:** medium, in steering and tests for a retreat with traffic behind and a moving berth.

### 7. [bug] [medium] A course starting on a box face can go straight through the box

**Fixed 2026-12-20.**

- **Where:** `source/engine/ai/src/Courses.cpp:82-85,219-220,253-261` (`Keep` and `PlotCourse`).
- **Now:** Zero distance outside a box counts as inside. The direct leg ignores the entire box
  and the face gets no escape waypoint. A point exactly on a deck can therefore leave through
  its underside even when the course requires it to lift off first.
- **Better:** Exempt only strictly interior points. Include the face in escape generation and
  accept the outward normal at equality. Check both directions, with and without a resting margin,
  and keep the existing exemption for an end inside.
- **Checked:** The probe used a box centred at zero with half sizes (20, 2, 20), clearance 5 and
  resting distance 1. From (0, 2, 0) to (0, −20, 0) it returned two points. `LegClear` rejected
  that very leg even at zero clearance.
- **Effort:** small, in courses and its tests.

### 8. [yagni] [medium] The unused bulk tree loader makes subtree dependencies depend on spelling

**Fixed 2026-12-20.**

- **Where:** `source/engine/ai/src/BehaviourTree.cpp:195-199,220-223` (`Define` and `Flatten`),
  `source/engine/sim/src/DefinitionRegistry.cpp:162-170` (`Names`) and `docs/ai.md:512-529`.
- **Now:** The guide recommends defining every loaded tree at once. The registry supplies names
  in lexical order. A tree called `trip` can include `leg`, but renaming the parent to `journey`
  makes the same pair fail because `leg` has yet to be defined. The single-tree API already lets
  the caller supply dependencies first, as J03 requires.
- **Better:** Remove the unused bulk entry point and show ordered calls to `DefineTree` in the
  guide. Leave dependency resolution for a consumer that needs to load a whole set.
- **Checked:** Traced the ordered map in `source/engine/sim/include/jettison/sim/DefinitionRegistry.h:153`.
  `rg 'Behaviours|ai/BehaviourTree' source ../manifest/source` found no consumer outside the module.
  The subtree test at `source/engine/ai/tests/BehaviourTreeTests.cpp:659-683` defines each tree
  explicitly. Neither open queue calls for bulk loading.
- **Effort:** small, in the behaviour header, implementation and guide.

### 9. [dry] [medium] Three callers reconstruct the same moving point on rails

**Fixed 2026-12-20.**

- **Where:** `source/engine/ai/src/Steering.cpp:523-529` (`PlaceVelocity`),
  `source/engine/dock/src/Docks.cpp:1155-1166` (`BerthVelocity`) and
  `../manifest/source/apps/client/src/HelmReadout.cpp:245-251` (closing speed).
- **Now:** Steering, the clamp and the pilot's display each build another `OnRails` from a marker,
  rotating the local offset and adding it to the marker's offset. These three calculations must
  agree on a turning platform or a pilot matching the displayed speed can miss the clamp.
- **Better:** Give physics one helper for a point on existing rails. Keep the offset arithmetic
  in its present order and pass the result to `RailsVelocity`. Leave the height and choice of
  simulation time with each caller.
- **Checked:** Searched both trees for `RailsVelocity` and read the three calls and
  `source/engine/physics/src/PhysicsWorld.cpp:1627-1650`. The copies agree today. The dock tests
  at `source/engine/dock/tests/ApproachTests.cpp:698-730` cover landing and clamping on a wheel.
- **Effort:** small, across physics, AI, dock and the Manifest client at its next SDK update.

## Looked at and sound

- The clang-debug build and AI CTest suite passed through `scripts/heavy.sh` with CTest at `-j 24`.
  The scratch probe ran separately. The opt-in lane benchmark stayed skipped.
- The mixed-speed query includes actual frame traffic. Braking follows separation and the paired
  obstacle test checks both orders. Steering and the clamp now follow rotating rails.
- Saved tree fingerprints guard ticking, waking and halting. The same-size replacement test checks
  a fresh start and unchanged resumption. Quiet skips match ordinary stepping byte for byte.
- The graph suite checks shortest costs against an independent all-pairs calculation. Manifest uses
  the graph for routes and waypoints for cruise. Utility scoring preserves the first tie.
