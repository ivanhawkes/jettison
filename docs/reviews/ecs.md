# Review: ecs

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The scheduler gives a repeatable order and reports cycles precisely. The most useful change is to
give a component the same identity in access declarations as it has in an EnTT view.

## Findings

### 6. [bug] [medium] A const reader can escape conflict detection with a writer

**Fixed 2026-12-20.**

- **Where:** `source/engine/ecs/include/jettison/ecs/Scheduler.h:43-51`, `Access::Of` and `Writing`,
  and `source/engine/ecs/src/Scheduler.cpp:100-103,266`, `ConflictsWith` and `Ambiguities`.
- **Now:** A reader declaring `Access::Of<const Position>()` to match its `view<const Position>()`
  gets a different type hash from a writer declaring `Writing<Position>()`. Both use the same
  storage. The scheduler reports no ambiguity even though swapping their registration order
  changes the value read. This affects the diagnostic. Systems still run serially.
- **Better:** Use `entt::type_id<Components>().hash()` in both packs. EnTT already removes qualifiers
  and references there. Test that the unordered reader and writer appear as a pair in either
  registration order and that two readers remain compatible.
- **Checked:** Built and ran `build/reviews/modules/ecs/const-access.cpp` against the debug scheduler.
  The reader saw the writer's change from 1 to 2 and the scheduler reported zero pairs. Checked
  `build/clang-debug/_deps/entt-src/src/entt/entity/registry.hpp:1027,1035` and
  `core/type_info.hpp:150-152,216-220` under the same EnTT root. Found const views in both projects
  but no current declaration starting with a const component in either.
- **Effort:** small, in the header and ECS suite.

### 7. [resilience] [medium] A missing system can be detected only after queued commands take effect

**Fixed 2026-12-20.**

- **Where:** `source/engine/ecs/src/Scheduler.cpp:147,185-209`, `Register`, `Validate` and `Run`,
  and `source/engine/sim/src/SimWorld.cpp:254-273`, `SimWorld::Step`.
- **Now:** If a required predecessor is missing, the first ordinary step drains and applies commands
  before `Run` checks the schedule. The clock stays put on failure, but command effects remain.
  Fixing registration and retrying cannot replay the original queue. The shell's explicit check
  covers the frame scheduler (`source/engine/app/src/Application.cpp:1059`). The host finishes
  world setup without checking the world's schedule (`source/engine/host/src/Session.cpp:142-156`).
- **Better:** Move the cached early return into `Scheduler::Validate`. Call it at the start of
  `Step` and keep the call in `Run` for standalone schedulers. Registration already clears the flag.
  Extend the orphan case with a queued command and check that the queue and state survive refusal,
  then register the missing system and check that the command takes effect once.
- **Checked:** Traced both paths. `QuietInOrder` validates before `FastForward` can fall back to
  `Step` (`source/engine/sim/src/SimWorld.cpp:194-206,277-293`). The case in
  `source/engine/sim/tests/FastForwardTests.cpp:187-198` checks the throws without a queued command.
  The partial step was confirmed by source inspection only.
- **Effort:** small, across ECS, SimWorld and the simulation suite.

## Looked at and sound

- The clang-debug build and ECS suite passed through `scripts/heavy.sh` with CTest at `-j 24`.
- Verified the five previous fixes, including the app and dock ambiguity checks, the dependency
  removals and the transient zone around each system. Profiling was off for this build.
- The earliest ready system wins. Optional edges enter the same ordering and reachability checks
  as required ones when present. A refused cycle leaves the previous order intact.
- Checked the frame loop, quiet skips and Manifest's hosted order checks. The scheduler uses
  registration order to break ties and never relies on component hash order.
