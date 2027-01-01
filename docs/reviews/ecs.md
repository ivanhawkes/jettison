# Review: ecs

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

The scheduler preserves constraints and declared conflicts across batches. The most useful change
is to complete the physics declarations so the scheduler can keep writers to the event queue apart.

## Findings

### 8. [bug] [medium] Two physics systems hide writes to the shared event queue

- **Where:** `source/engine/physics/src/Parts.cpp:30-38,99-110,249-264,293-297`
  (`VehicleParts::Attach`, `HasRoom` and `RaiseRest`) and
  `source/engine/physics/src/PhysicsWorld.cpp:1607-1623` (`PhysicsWorld::Attach`).
- **Now:** A part reaching rest and a joint breaking both append to the event vector. Neither
  system declares that write. The two are ordered against each other, but an independent system
  declaring only an event write can share a batch with either. Concurrent appends race.
  The parts system also reads the transform and both frames when checking clearance without
  declaring them. These omissions defeat both batching and the ambiguity report.
- **Better:** Add `Sim::EventQueue` to both write lists and `Sim::Transform`, `Sim::InFrame` and
  `LocalFrame` to the parts reads. In a physics fixture register an unconstrained queue writer
  and check that `Ambiguities` pairs it with both systems. Check the parts reads with separate
  writers for each type.
- **Checked:** Traced `source/engine/ecs/src/Scheduler.cpp:199-204,327-332` and
  `source/engine/sim/include/jettison/sim/Events.h:35-38`. The frame lookups are in
  `source/engine/sim/src/Snapshot.cpp:180-183` and `source/engine/physics/src/Components.cpp:341-344`.
  No race reproduced in Manifest. Its parallel comparison checks state hashes
  (`../manifest/source/game/policy/tests/PolicyTests.cpp:3298-3335`), which exclude events.
- **Effort:** small, in physics registration and tests.

### 9. [tests] [medium] The worker test can miss storages created too late

- **Where:** `source/engine/ecs/tests/EcsTests.cpp:382-415` (worker ordering) and
  `source/engine/ecs/src/Scheduler.cpp:269-282` (parallel `Run`).
- **Now:** The callbacks only log names. The test checks one written type after the phase.
  Moving storage preparation after the callbacks or dropping preparation for reads would pass.
  Either can let a system create a storage while another thread reads the registry's table.
- **Better:** In the first batch have both callbacks inspect a const registry for all three
  storages, including the other system's and the read-only Velocity. Record each result separately
  and check both after the join. Start with a fresh registry for each worker count.
- **Checked:** EnTT's mutable `assure` inserts a missing pool and the const overload returns null
  (`build/clang-debug/_deps/entt-src/src/entt/entity/registry.hpp:221-252`). The const checks
  therefore cannot create the storages they are testing for.
- **Effort:** small, in the ECS suite alone.

### 10. [docs] [medium] The host example assigns random draws in storage order

- **Where:** `docs/simulation.md:468-478` and `source/test/consumer/main.cpp:111-121`
  (the race's `advance` system).
- **Now:** Both copies walk a Token view and give each piece the next random draw. Repacking
  the same entities can change which piece gets the bonus. Both declare only Token writes,
  so the example also omits the generator write required by `docs/simulation.md:127-130`.
- **Better:** Declare `Writing<Token, Math::Random>()` and fetch each token by entity in
  `Sim::InEntityOrder<Token>(registry)`. Check the same pieces with reversed component insertion
  order at the same seed and compare squares by entity.
- **Checked:** Found both copies with `rg -F "Writing<Token>" docs source ../manifest/source`.
  `source/engine/sim/include/jettison/sim/Order.h:17-24` supplies the order. The example has
  only one system, so there is no competing generator user today.
- **Effort:** small, in the consumer and guide.

## Looked at and sound

- The clang-debug build at `-j 5` and ECS suite at `-j 4` passed through `scripts/heavy.sh`.
- Verified both previous fixes. Const access uses the same type identity, and a missing system
  leaves queued commands intact for a retry (`source/engine/sim/tests/FastForwardTests.cpp:187-208`).
- Traced optional edges, cycle rejection and the earliest ready tie-break. Direct edges suffice
  for batching because every link advances the batch. The frame runs serially and the world
  opts into workers, as settled in J31.
