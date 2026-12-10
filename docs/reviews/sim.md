# Review: sim

Reviewed at `e8a0a628`, 2026-12-10, by Sol at high effort.

The save and replay paths have good coverage, and a refused load now preserves physics placement.
The most worthwhile remaining change is to express the load contract in the service API, so a
service's last step cannot fail after the world has been replaced.

## Findings

### 1. [structure] [medium] Service commits can throw after the world has been replaced

**Fixed 2026-12-10.**

- **Where:** `source/engine/sim/include/jettison/sim/SimWorld.h:151-160`, `WorldService::Load`;
  `source/engine/sim/src/SimWorld.cpp:408-446`, `SimWorld::Load`;
  `source/engine/sim/tests/SimTests.cpp:297-307`, `Expected::Load`.
- **Now:** Physics clears its placement stamp at commit, and the queue is built before the registry is
  replaced. The remaining contract is in comments. The preparation method has mutable access to the
  live service, and the returned `std::function<void()>` can throw. The suite's `Expected` service
  already copies a string at commit, which can allocate. If a commit throws, the registry, clock,
  queue and preceding services have already taken the save. The remaining services still hold their
  previous state.
- **Better:** Give the service a const preparation method that returns prepared state. Apply it to
  the live service through a `noexcept` commit operation. For a callable-based implementation, accept
  only commits invocable without throwing. Copy or allocate during preparation and move the finished
  state into place at commit. Update the test service and use its long string case to exercise that
  pattern.
- **Checked:** `build/reviews/modules/sim/commit_boundary.cpp` loaded a valid save and failed the
  second service's string allocation at commit. `Load` threw, the clock had advanced to the
  saved step, the first service held the saved value, and the second still held its old value.
  The suite checks that a second service can refuse during preparation while both services keep
  their old states
  (`source/engine/sim/tests/SimTests.cpp:830-841`). The prepared state in Manifest's production
  services is moved into place (`../manifest/source/game/world/src/Identities.cpp:455-459` and
  `../manifest/source/game/command/src/Requests.cpp:356-360`).
- **Effort:** medium. The SDK change touches physics, Manifest's identity and request services, and
  the service fixtures.

## Looked at and sound

- The `clang-debug` build and `sim` suite passed through `scripts/heavy.sh`. The targeted
  physics regression also passed, including refusal by a service after physics prepared its state
  (`source/engine/physics/tests/RoomTests.cpp:424-470`).
- The replay fixture keeps queued commands, entity generations and the random stream across a load.
  Stepping and fast-forwarding agree byte for byte at the alarm boundaries.
- Capture refreshes the same entities in place. Tests cover frame changes, replaced and recycled
  identifiers, and reuse with a second world. The shell publishes staged snapshots before resyncing.
- Registration rejects in-place deletion for saved components, and a world keeps its address.
  The load checks use EnTT's own storage and preserve the packed order of the saved entries.
- Definition layers replace a type's set only after every file reads. Controller checks and
  ordered, localisable event reasons follow the settled rules.
