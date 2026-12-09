# Review: sim

Reviewed at `f33d7c6f`, 2026-12-09, by Sol at high effort.

The usual save, replay and quiet-step paths have good coverage. The first change I would make is to give
world loads a clear commit boundary, so a refused load leaves both the registry and its services intact.

## Findings

### 1. [resilience] [medium] A refused load can change a live world service

**Partly fixed 2026-12-09:** physics clears `placedAt` in its commit, and the queue is built before the
registry is replaced. A read-only preparation method for services, with a `noexcept` commit, is open: it
changes Manifest's services too.

- **Where:** `source/engine/sim/src/SimWorld.cpp:404-439`, `SimWorld::Load`;
  `source/engine/sim/include/jettison/sim/SimWorld.h:134-143`, `WorldService::Load`;
  `source/engine/physics/src/PhysicsWorld.cpp:2090-2101` and `:2266-2273`, `PhysicsWorld::Load`.
- **Now:** The world asks its live services to read before it knows whether the whole save fits.
  Physics clears `placedAt` as soon as it starts reading, so a save refused by physics or by a later
  service can change the running world's answer to `PlacedAt()`. Manifest uses that answer to locate
  moving stations in cruise checks (`../manifest/source/game/space/src/Cruise.cpp:873` and `:1030`).
  This breaks the load contract in `docs/persistence.md:171-176`. The commit boundary also leaves
  the command queue to grow by allocation after the registry and clock have been replaced.
- **Better:** Move the physics reset into its commit. Give services a read-only preparation method
  that returns staged state with a `noexcept` commit into the live service. Build the replacement
  queue during preparation and move it into place with the registry. Extend the service test to let
  a second service refuse and compare a public observation from the first service as well as the save.
- **Checked:** `build/reviews/modules/sim/world_contracts.cpp` loaded a world save with physics first
  and a scenario service that refused under changed rules. The saved bytes stayed equal and
  `PlacedAt()` went from 0.250 s to empty. The suite's refusal check observes the hash alone
  (`source/engine/sim/tests/SimTests.cpp:800-814`).
- **Effort:** small for the physics reset and regression test. Medium for the commit boundary,
  which also touches Manifest's identity and request services.

### 2. [speed] [medium] Snapshot capture sorts the same entities every frame

**Fixed 2026-12-09.**

- **Where:** `source/engine/sim/src/Snapshot.cpp:109-139`, `Capture`;
  `source/engine/sim/include/jettison/sim/SimWorld.h:246-280`, `ShowInSnapshots`;
  `source/engine/app/src/Application.cpp:152-159`, `ShellComposition::RegisterWorld`.
- **Now:** Capture clears the transform list, sorts it by identifier and builds its slot table again.
  The shown-component path copies values in EnTT's storage order into last capture's sorted slots
  and sorts the values again. When a slot alternates between a body with a named collision layer and
  one with none, its string buffer is repeatedly discarded and allocated, even with the same entities
  and unchanged layers. This breaks the steady-size allocation claim in `docs/simulation.md:163-165`.
- **Better:** With the same size and the same full entity identifiers, refresh the values in the
  sorted arrays and keep the transform slots. Rebuild through the existing path when membership
  changes, including when an entity index returns with a new generation. Keep the sorted order for
  readers such as the tie break in `source/engine/physics/src/SnapshotPicker.cpp:185-187`.
- **Checked:** `build/reviews/modules/sim/snapshot_cost.cpp` used 2,000 transforms and bodies with belt
  shape names (`source/test/belt_benchmark.cpp:41`, `:80-96`, `:190-196`). The current capture took
  146 microseconds and the in-place sketch took 38 at `-O2`. With a named layer on half the bodies,
  capture took 169 microseconds and 1,000 allocations per capture after warm-up. The sketch took
  40 microseconds and zero allocations. These are capture timings from a stand-alone probe.
- **Effort:** medium, in snapshot capture and its tests. Cover a same-size replacement, a frame
  change and reuse of a snapshot from another world.

### 3. [bug] [medium] A save loses the packed order of components with stable addresses

**Fixed 2026-12-09.**

- **Where:** `source/engine/sim/include/jettison/sim/SimWorld.h:206-226`, `RegisterComponent`;
  EnTT's pinned `entt/entity/snapshot.hpp:104-112` and `:244-260`.
- **Now:** EnTT's in-place deletion policy leaves a hole when a component is removed. The snapshot
  writes each hole and the loader skips it. A valid save comes back with a different hash immediately.
  The next insertion fills the hole in the original and appends in the loaded world. This breaks the
  packed-order promise in `docs/simulation.md:217-223` and the single-hash decision in
  `docs/decisions.md:33-37`.
- **Better:** Reject in-place deletion in `RegisterComponent<T>` with a static assertion on the
  EnTT storage policy and state the requirement in the SDK. Supporting this policy would require a
  faithful restore of both packed slots and the order in which holes are reused.
- **Checked:** `build/reviews/modules/sim/stable_storage.cpp` registered a normal reflected component
  with EnTT's `in_place_delete`, removed its middle value and loaded its own save. Saving again
  dropped four bytes and changed the hash. The next insertion gave packed traversals of
  `13, 14, 11` and `14, 13, 11`. Neither checkout explicitly opts a saved component into this policy.
- **Effort:** small to restrict registration and document it. Supporting the policy would touch the
  save format and need a continuation test that exercises hole reuse.

### 4. [structure] [medium] Moving a live world leaves its callbacks reading the old world

**Fixed 2026-12-09.**

- **Where:** `source/engine/sim/include/jettison/sim/SimWorld.h:184-188`, `SimWorld`;
  `source/engine/physics/src/PhysicsWorld.cpp:1090-1104`, `PhysicsWorld::Attach`;
  `source/engine/sim/include/jettison/sim/Stepper.h:21-22` and `:66-68`.
- **Now:** The implicit move transfers systems and services, including the physics callback that
  captured the original world by reference. Once moved, physics still reads the old clock while
  the new clock advances. Destroying the old world leaves that callback with a dangling reference.
  A stepper attached before the move also still points at the original. The host already gives its
  world a stable address with `make_unique` (`source/engine/host/src/Session.cpp:148-153`).
- **Better:** Delete the world's copy and move operations explicitly. For a caller that transfers
  ownership of a world, transfer the owning pointer.
- **Checked:** In `world_contracts.cpp`, two steps after a move left physics at 0.375 s and the new
  clock at 0.500 s, with the old world still alive. The hosted Jettison and Manifest paths keep the
  world at its original address.
- **Effort:** small, in `SimWorld.h` and a build of the consumers to check the ownership contract.

### 5. [simplify] [medium] Save loading builds a second membership index for every storage

**Fixed 2026-12-09.**

- **Where:** `source/engine/sim/src/SimWorld.cpp:34-59`, `EntityInput`;
  `source/engine/sim/include/jettison/sim/SimWorld.h:56-86` and `:215-226`, `SnapshotInput`.
- **Now:** The loader inserts each entity and each component's owner into a temporary `std::set`
  to rule out duplicates. This adds a tree node allocation and logarithmic lookup for every live
  entry in an ordinary save. EnTT already inserts each entry into the destination storage before
  asking the archive for the next one (`entt/entity/snapshot.hpp:236-259`).
- **Better:** Check the destination storage before EnTT inserts. For component owners, keep the
  registry validity check and ask the component's sparse set whether it already contains that
  identifier. For the entity list, use the entity storage's `current` lookup so an index already
  seen is caught regardless of its version.
- **Checked:** In `build/reviews/modules/sim/load_cost.cpp`, a world of 2,000 entities with transforms
  and frame IDs loaded in 1.62 ms with 12,057 allocations. The scratch change took 1.05 ms with
  6,060 allocations and wrote back identical bytes. All 39 sim cases passed with the scratch change.
- **Effort:** small, in the two snapshot readers. The existing duplicate and round-trip cases
  exercise the checks.

## Looked at and sound

- The `clang-debug` build and `sim` suite passed through `scripts/heavy.sh`.
- The replay fixture keeps pending commands, entity generations and the random stream across a load.
  Stepping and fast-forwarding agree byte for byte at the alarm boundaries, and queued commands
  force a full step. The clock jumps directly to the quiet boundary.
- Snapshots distinguish recycled entity identifiers and stop interpolation at frame changes. The
  shell joins the worker and publishes staged snapshots before resyncing the world.
- The definition registry uses the shared VFS layering rules. A refused layer leaves the previous
  set in place. Controller checks and ordered, localisable event reasons follow the settled rules.
