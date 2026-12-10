# Review: ecs

Reviewed at `a8256ae1`, 2026-12-08, by Fable at high effort.

The module is one class of 350 lines and it is sound: the order is the same every run, a bad registration is
refused where it is made with the names in the message, and the suite pins each rule. I found no bug in
ordinary play. What is weak is what the scheduler is told and what it tells: a system that declares no access
is taken to touch nothing, so `Ambiguities` answers "none" for the systems most likely to be unordered. The
one thing most worth doing is to make an undeclared access conflict with everything, and to run that check
in the engine's own suites.

## Findings

### 1. [structure] [medium] A system declaring no access is taken to touch nothing, and `Ambiguities` skips it

**Fixed 2026-12-10.**

- **Where:** `source/engine/ecs/include/jettison/ecs/Scheduler.h:35-54`, `Access`;
  `source/engine/ecs/src/Scheduler.cpp:57-61`, `Access::ConflictsWith`; the shell's frame systems,
  `source/engine/app/src/Application.cpp:749-1093`.
- **Now:** A default `Access` has no reads and no writes and conflicts with nothing, and that is also what a
  system has that never declared. Twelve of the shell's 21 frame systems pass `{}`
  (`Application.cpp:752`, `:767`, `:781`, `:846`, `:948`, `:957`, `:970`, `:988`, `:1003`, `:1024`,
  `:1073`, `:1087`): they work through `this` on the world, the UI, the resources and the renderer, which
  are not components. `Ambiguities` is documented to list what registration order decides
  (`Scheduler.h:104-106`, `docs/simulation.md:109-111`), and it cannot list these, though registration
  order is all that orders `shell.bodies` against `resource.update` and everything after it,
  `scripts.reload`, `render.reload` and `shell.ui` against each other, and `shell.levels`, `shell.smoke`
  and `shell.benchmark` against each other (`docs/app-shell.md:140` says each names the one before it).
  A game's system that leaves `.access` out gets the same silence: Manifest asserts
  `Ambiguities(...).empty()` over its hosted step in three suites (`TravelTests.cpp:342`,
  `ProcurementTests.cpp:338`, `LanesTests.cpp:440`) and each would still pass. Nothing in Jettison calls
  `Ambiguities` outside this module's suite, so the engine's own declarations (the shell's, physics, ai,
  dock, transit, spatial) are checked only by the game. And for J31, the undeclared systems are exactly the
  ones a parallel scheduler would run beside anything.
- **Better:** Make "not declared" a state of its own, and the safe one:

  ```cpp
  struct Access
  {
  	std::vector<entt::id_type> reads;
  	std::vector<entt::id_type> writes;

  	// False for a system that declared nothing: it may touch anything, so it conflicts with every
  	// system. Of() sets it; Of<>() declares a system that touches no component.
  	bool declared{false};
  ```

  `ConflictsWith` returns true when either side is undeclared. The shell's twelve stay `{}` and now mean
  what they do. Then two tests where the engine's systems are attached: in `app/tests/GameTests.cpp`, that
  no phase of the frame has an ambiguity (it will first name the groups above; an `after` each settles
  them, or the test lists the pairs left to registration order); and in an engine suite that attaches
  spatial, steering, physics and the docks to one world, as Manifest's `LanesTests.cpp:425-440` does.
- **Checked:** `build/reviews/modules/ecs/probe.cpp`, against the built library: a system writing a
  component and one registered with `{}` give no ambiguity. Counted the `{}` registrations in
  `Application.cpp`; `rg Ambiguities` over both repositories. The module's own cases still hold with the
  change by reading: the one undeclared system that meets `Ambiguities` (`EcsTests.cpp:227`, the barrier)
  is ordered by a chain.
- **Effort:** small in `ecs` (the flag, a line in `ConflictsWith`, a case in the suite); medium with the
  frame's unordered groups settled and the two tests. The default flipping is the developer's decision.

### 2. [structure] [medium] The scheduler knows every system's name and times none of them

**Fixed 2026-12-10.** With `JETTISON_PROFILE_ZONE` gone (dry-yagni.md W1), `Run` calls Tracy's
`ZoneTransientN` itself, and no macro of ours was added. Not seen in a capture: no profiling tree
was built here.

- **Where:** `source/engine/ecs/src/Scheduler.cpp:171-179`, `Scheduler::Run`;
  `source/engine/profile/include/jettison/profile/Profile.h:39-47`.
- **Now:** A system is in a Tracy capture only if its own body opens a zone. Twelve of the shell's 21 do,
  each writing its name a second time as the zone's literal (`Application.cpp:756`, `:771`, `:785`,
  `:830`, `:867`, `:883`, `:898`, `:914`, `:961`, `:1007`, `:1028`, `:2763`); `sim.events`,
  `scene.debug`, `scripts.reload`, `render.reload`, `shell.marks`, `render`, `shell.levels`,
  `shell.smoke` and `shell.benchmark` open none of their own. Of the engine's eight simulation systems
  four do, under names that are not the systems' (`Physics::Step`, `Dock::Docks::Step`,
  `Ai::Steering::Step`, `Spatial::FrameIndices::Update`); `flight`, the behaviour trees, passages and
  portals do not. In Manifest, nine of the hosted step's fifteen systems are in files with no zone at all
  (policy and seizure, travel, lanes, cruise and gates, life support, pricing and berths). So a capture
  cannot say where a step's time went, system by system, which is the question J31 waits on
  (`docs/scope.md:23`, "until a profile shows a phase needs it").
- **Better:** Open the zone in `Run`, named by the system. `JETTISON_PROFILE_ZONE` needs a literal,
  since Tracy keeps the pointer; for a name in a string Tracy has the transient zone, which copies it
  (`ZoneTransientN`, `_deps/tracy-src/public/tracy/Tracy.hpp:149`), is empty without `TRACY_ENABLE`
  (`Tracy.hpp:29`) and does nothing until a profiler connects (`client/TracyScoped.hpp:55-62`, with
  `TRACY_ON_DEMAND` set at `source/external/CMakeLists.txt:415`).

  ```cpp
  // Profile.h. A zone whose name is not a literal: Tracy copies the name each time, so it is for a
  // zone a system, not a zone an item.
  #define JETTISON_PROFILE_ZONE_NAMED(name) ZoneTransientN(jettisonZone, name, true)

  // Scheduler::Run
  for (const std::size_t index : m_order[Index(phase)])
  {
  	const SystemDescription &system = m_systems[index];
  	JETTISON_PROFILE_ZONE_NAMED(system.name.c_str());
  	system.run(registry, deltaTime);
  }
  ```

  `ecs` gains `profile` in `DEPENDS`, a tier below it. The twelve zones in `Application.cpp` that repeat
  a system's name go; the zones inside a system (`render.collect`, `Manifest.Trade.Sell`) stay.
- **Checked:** Read every `JETTISON_PROFILE_ZONE` in both repositories against the registered systems, and
  Tracy's macro and constructor. Not confirmed in a capture: `build/reviews/modules/profile/capture.sh`
  and `tracy-csvexport` on the profiling build would show whether the export groups the zones by system
  name, as I expect of source locations with the same text.
- **Effort:** small: one macro, four lines in `Run`, a line in `ecs/CMakeLists.txt`, twelve lines out of
  `Application.cpp`, and `ecs --> profile` in the graph of `docs/architecture.md`.

### 3. [resilience] [medium] The cycle error names every system the cycle holds up, not the cycle

**Fixed 2026-12-10.**

- **Where:** `source/engine/ecs/src/Scheduler.cpp:133-143`, in `Scheduler::Sort`.
- **Now:** When no system is ready, the message lists every system not yet placed and says they "form a
  cycle". That is the cycle plus everything ordered after it. In the probe, `market` runs after `audit`,
  `travel`, `berths` and `seizure` hang off `market` in a chain, and `audit` is then registered after
  `market`: the error is "the order constraints among 'market', 'travel', 'berths', 'seizure', 'audit'
  form a cycle", and the cycle is `market` and `audit` alone. Manifest's hosted step is twenty systems,
  most of them downstream of the market's, so a cycle closed near its head names most of the step.
- **Better:** Name the loop. Every unplaced system has an unplaced one that precedes it, so from any of
  them walk back through `Precedes` until a system comes round again; the names between its two visits
  are a cycle, in order. Print it as a chain: "'audit' runs after 'market', which runs after 'audit'".
  About ten lines in place of the seven there, and the two messages the suite pins
  (`EcsTests.cpp:114`, `:171`) change with it.
- **Checked:** `build/reviews/modules/ecs/probe.cpp` printed the message quoted above.
- **Effort:** small, inside `Sort` and the suite.

### 4. [structure] [medium] `ecs` links `core` and `reflect` and uses neither, and `scene` links `ecs` unused

**Fixed 2026-12-10.** `core`, `reflect` and `Systems()` had gone already (dry-yagni.md Y3, Y4); `scene`'s edge
and the state machine in the layout go now.

- **Where:** `source/engine/ecs/CMakeLists.txt:2-4`; `source/engine/scene/CMakeLists.txt:9`;
  `docs/architecture.md:61` and `:223`; `Scheduler.h:96`, `Scheduler::Systems`.
- **Now:** `Scheduler.h` includes EnTT and the standard library, and `Scheduler.cpp` its own header; no
  file of the module includes anything of `core` or `reflect`. The two are in `DEPENDS` all the same,
  so the suite links them with spdlog and yaml-cpp behind them, and the module graph draws
  `ecs --> reflect`. Nothing under `source/engine/scene` includes the module's header or names `Ecs::`,
  yet `scene` lists `ecs`. The source layout in `docs/architecture.md:61` still gives the module "the
  state machine utility", deleted on 2026-11-26 (`docs/scope.md:39`). And `Systems()` is called only by
  this module's suite (`EcsTests.cpp:172`): every other caller asks for `Order`.
- **Better:** Take `core` and `reflect` out of the module's `DEPENDS` (leaving `profile` if finding 2 is
  taken, or none), `ecs` out of `scene`'s, the edge out of the graph and the four words out of the
  layout. Drop `Systems()` and let the suite's case count `Order`'s names.
- **Checked:** `build/reviews/modules/ecs/mutants.sh` links the suite from `EcsTests.cpp.o`, a
  `Scheduler.o` and doctest alone, and it runs. `rg 'Ecs|ecs/' source/engine/scene` and
  `rg 'Systems\(\)'` over both repositories find nothing else. Not confirmed by a configure with the
  lines removed.
- **Effort:** small: two CMake files and two lines of `docs/architecture.md`.

### 5. [tests] [medium] Two rules can be broken with the suite still passing

**Fixed 2026-12-10.**

- **Where:** `source/engine/ecs/tests/EcsTests.cpp:196-218` and `:37-44`; `Scheduler.cpp:59`, `:104` and
  `:12`.
- **Now:** Built against a `Scheduler.cpp` with one line changed, the suite passes all 38 assertions in two
  cases. With `Intersects(writes, other.writes)` removed from `ConflictsWith`: no two systems in the suite
  write the same component, so two writers of one thing, the plainest conflict, is never asked.
  With `m_validated = false` removed from `Register`: no case registers after a `Validate` that passed
  and then runs, so a system added late that names no one would run unchecked. The first case
  (`:37-44`) compares the enum's values with each other, which holds however the lists drift: what the
  frame walks is `kTickPhases` (`Application.cpp:1724`) and what `Run` indexes by is `kPhaseCount`
  (`Scheduler.cpp:12`), each kept by hand beside the enum, and a phase added after `Render` in one and
  not the others indexes `m_order` past its end.
- **Better:** One line in the access case:
  `CHECK(Access::Of<>().Writing<Health>().ConflictsWith(Access::Of<>().Writing<Health>()));`. One case
  that validates, registers a system after one that is missing, and expects `Run` to throw. And in place
  of the first case, `kPhaseCount` defined as `kTickPhases.size()` with a `static_assert` in
  `Scheduler.cpp` that each entry of `kTickPhases` is the phase of its index, so the build holds the
  three together and no test has to.
- **Checked:** `build/reviews/modules/ecs/mutants.sh`, six changes: these two pass (`no-write-write`,
  `no-revalidate`); the other four fail the suite, as they should (the chain dropped from
  `Ambiguities`, the ordering ignored by it, the rollback of a system that closes a cycle, and
  `Validate` passing over `before`).
- **Effort:** small, the suite and three lines of `Scheduler.cpp`.

## Looked at and sound

- **The order.** `Sort` takes the earliest-registered system that is ready, so the order depends on
  names and registration alone; type hashes are only compared for equality, and nothing reads an
  address or a container's order. It sorts again at every `Register`, which is start-up work for the
  twenty or so systems a phase has.
- **A refused registration leaves the scheduler as it was.** `m_order` is assigned only after `Sort`
  returns, and the system is popped on a throw; the suite's case fails with the rollback removed.
- **Constraints across phases** are refused in both directions and for `afterIfRegistered` too,
  whichever of the two systems is registered first.
- **`Ambiguities`' chains.** The closure is right because run order is a topological order: a column is
  complete before any later one reads it. The suite fails with the chain step removed.
- **Validating on the first `Run`,** with a `mutable` flag: a world has no moment when registration
  ends, so `SimWorld::Step` relies on it, and the shell validates at start-up as the header asks. One
  thread uses a scheduler at a time.
- **The suite** passes at this commit (10 cases, 38 assertions), built through `scripts/heavy.sh`.
- **The documents.** `docs/simulation.md`'s section on the scheduler and the glossary's "System" say what
  the code does; `docs/decisions.md` settles nothing about this module.
