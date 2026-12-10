# Review: ai

Reviewed at `8f4b41d4`, 2026-12-09, by Sol at high effort.

Pathfinding, scoring and replay have good coverage. The first change I would make is to let steering
see fast traffic while flying a slow destination.

## Findings

### 1. [bug] [high] A slow destination hides fast traffic until too late to steer clear

**Fixed 2026-12-10.**

- **Where:** `source/engine/ai/src/Steering.cpp:537-554`, `Steering::Step`.
  `source/engine/ai/include/jettison/ai/Steering.h:234-240` describes the query's reach.
- **Now:** The search radius assumes two vehicles closing at the steered vehicle's destination speed.
  A slow approach or holding point cuts the range even when the ship is still carrying speed or another
  vehicle is crossing at full speed. The braking check cannot act on a body outside that range. This
  breaks the braking decision in `docs/decisions.md:255-259`.
- **Better:** Keep the requested speed for flying the course. Size the obstacle query from actual
  closing speeds and the distance needed to react and brake. Use a conservative motion bound for each
  local frame, or index the obstacles' swept bounds so distant fast traffic expands only the queries
  it can affect. Keep the existing collision filters and identifier order.
- **Checked:** The scratch probe flew a coasting ship at 80 m/s past a ship holding a 2 m/s
  destination. With the default five-second lookahead, steering reacted at 61 m and the hulls touched.
  Adding an unused large shape widened only the query, through
  `source/engine/physics/src/PhysicsWorld.cpp:1367-1372`. Steering then reacted at 448 m and the hulls
  cleared each other. The lane benchmark gives both streams the same destination speed
  (`source/engine/ai/tests/SteeringTests.cpp:695-708`).
- **Effort:** medium, in steering and the spatial query, with a mixed-speed regression case.

### 2. [bug] [medium] Braking for one obstacle can undo braking for another

**Fixed 2026-12-10.**

- **Where:** `source/engine/ai/src/Steering.cpp:294-307`, `Avoid`, and `Steering.cpp:623-630`,
  `Steering::Step`.
- **Now:** Each obstacle clips one component of the demand. The correction for a later obstacle can
  push the demand back towards an earlier one. The final addition of separation can do the same.
  The outcome can depend on entity order even without a tie, and the demand can exceed the limit in
  the settled braking rule (`docs/decisions.md:255-259`).
- **Better:** Use steering and separation to propose a velocity. Resolve the closing limits and
  speed cap together on the final demand, with deterministic tie breaks and a defined fallback when
  traffic leaves no feasible velocity. For stationary obstacles outside the clearance, a final
  scale towards zero is a simple feasible fallback. Test opposing constraints and reversing their
  order, plus a moving obstacle for which scaling towards zero can make the closing speed worse.
- **Checked:** With two stationary obstacles each 1 m outside the clearance, the probe's allowed
  closing speed was 1 m/s for both. `Avoid` asked for 27.5 m/s towards the first in one order and
  26.9 m/s towards the second in the reverse order. The direct braking assertions in
  `source/engine/ai/tests/SteeringTests.cpp:124-130` use one obstacle.
- **Effort:** medium, in the velocity calculation and steering tests. Benchmark the traffic case.

### 3. [bug] [medium] Steering trails a rotating berth and docking can time out

**Fixed 2026-12-10.**

- **Where:** `source/engine/ai/src/Steering.cpp:514-531` and `:582-634`, `Steering::Step`.
  `source/engine/dock/src/Docks.cpp:305-320`, `MakePlatform`, and `:900-915`, `InClampReach`.
- **Now:** Steering turns a berth's target and waypoints with its rails, but only reads target motion
  from a `Physics::Velocity` component. Berths are transform markers on rails and have no such component.
  The ship has to trail the moving point to generate a closing velocity. The clamp also compares the
  ship's speed with the local frame's origin, so matching the motion of a berth away from that origin
  can itself prevent docking.
- **Better:** Derive a rails point's velocity from the frame model, relative to the local origin,
  using the same fixed-step convention as physics. Apply it to the active waypoint or final target
  and use the berth-relative velocity for arrival and clamp checks. Apply the approach speed limit
  relative to the point, then respect the ship's physical speed limit.
- **Checked:** A marker 200 m from the spin axis at 0.025 rad/s stayed about 5 m ahead of the ship
  after 60 s and never triggered arrival. The stationary control reached the point. With the actual
  dock system and a berth at the same radius, the stationary deck docked in 34 s. The rotating deck
  lost the reservation at 96 s. The dock fixture's ferry moves but keeps its heading
  (`source/engine/dock/tests/Fixture.h:38-53`).
- **Effort:** medium, across the rails motion helper, steering and the docking clamp.

### 4. [bug] [medium] A same-size tree edit resumes the replacement task with the old task's memory

**Fixed 2026-12-10.**

- **Where:** `source/engine/ai/src/BehaviourTree.cpp:352-359` and `:517-522`, `Tick` and `QuietFrom`.
  `source/engine/ai/src/Ai.cpp:89-95`, the saved behaviour state.
- **Now:** The tree's name and the number of saved nodes are enough to reuse its memory. A mod
  update that replaces a running leaf or rearranges branches without changing the count can hand
  a different task the old task's memory and skip its first tick. The quiet-step check can also
  use a stale wait or call the replacement task's wake with that memory. The shell allows saves
  with changed mods (`docs/persistence.md:292-297`), and the AI docs say incompatible tree state
  starts over (`docs/ai.md:299-303`).
- **Better:** Save a deterministic fingerprint of the tree with the node state. Include the flattened
  structure, task names and arguments, and timing. Use the same compatibility check before ticking,
  waking or halting saved nodes. Start a mismatched tree with fresh node state and keep its blackboard.
- **Checked:** Saved a one-node tree running `watch` with memory 700. Loaded it with the same tree name
  and `request` as its only task. The first call to `request` got `starting = false` and memory 700.
  The existing changed-tree case only resizes the saved array
  (`source/engine/ai/tests/BehaviourTreeTests.cpp:338-345`).
- **Effort:** medium, in tree definition, saved state and a save/load regression case.

## Looked at and sound

- The `clang-debug` build and AI CTest suite passed through `scripts/heavy.sh`. The scratch cases
  are in `build/reviews/modules/ai/probe.cpp`, with results in `current-probe.log`.
- Both shape sweeps now use the ship's collision filters. The regression at
  `source/engine/ai/tests/SteeringTests.cpp:426-453` covers local frames and groups.
- The independent shortest-path oracle checks cost and edge validity on directed graphs with ties
  and zero-cost edges. Course tests cover escape points just above a sphere and under a low ceiling.
- Utility scoring keeps the first tie and skips expensive inputs once they cannot change the result.
  The behaviour tests cover ordinary resumption, reactive and parallel halts, helm handover and
  byte-identical fast-forward through quiet steps.
- Manifest attaches the same steering system as the engine tests. Its route and cruise planners use
  the graph and course APIs. Its standing policies choose their own actions.
