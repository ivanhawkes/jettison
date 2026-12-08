# Review: time

Reviewed at `a8256ae1`, 2026-12-08, by Fable at high effort.

The module is small and its arithmetic is careful: the suite passes, and the accumulator hands out exactly
the steps the time makes over a thousand million uneven frames. The one thing most worth doing is to make
simulation time the step count times the step rather than a running sum. The sum is 28 steps from the count
after a simulated year and a minute from it after ten, and it is the only reason a save, a fast-forward and a
quiet step each carry a part for the clock.

## Findings

### 1. [structure] [high] Simulation time is a running sum of steps, and it parts from the step count

**Fixed 2026-12-09.**

- **Where:** `source/engine/time/src/Clock.cpp:64-69`, `SimClock::Advance`, and `:42-47`, `Restore`; the
  contract at `include/jettison/time/Clock.h:55-59` and `:78-80`; `source/engine/sim/src/SimWorld.cpp:257-263`
  (`FastForward`'s loop) and `:300` (the save); `sim/include/jettison/sim/SimWorld.h:157-161` (`lastBegan`).
- **Now:** `Advance` adds the fixed step to `m_now`. Within each power of two of the time every add rounds
  the same way, so the error does not average out: it grows about fourfold each time the world's age doubles.
  At 1/60 s, `Now()` less `Step()` times the step is -0.004 s after 30 simulated days, -0.023 s (1.4 steps)
  after 90, -0.47 s (28 steps) after a year, -2.3 s after two, +13 s after five and +61 s after ten. No play
  breaks on it today, since no code compares the two. But the header promises "simulation seconds since
  the start of the game", and there are two answers to that. The world places rails, orbits and docks by
  `Now()` (`physics/src/PhysicsWorld.cpp:1097`, `dock/src/Docks.cpp:473`, Manifest's
  `game/travel/src/Travel.cpp:187`); Manifest counts its days and deadlines in steps and shows the date as
  the step times the step (`apps/client/src/ClientModel.cpp:378-379`). A world that runs for years is the
  game, so its worlds reach these ages. The sum also costs parts that exist only for it: `Restore` takes
  the time's bits and the save holds them; `FastForward` advances the clock one step at a time over the steps
  it passes, 12 ns a step in the debug build and 1.5 ns optimised, so a quiet day is 62 ms or 8 ms of adding;
  `Quiet::skip` is handed `lastBegan`; and comments in three files say why. The fixed step itself is held
  three times (`SimWorld::m_fixedStep`, the accumulator's, and the argument of every `Advance`).
- **Better:** The clock owns the step and derives the time, rounded once whatever the world's age:

  ```cpp
  class SimClock
  {
    public:
  	explicit SimClock(double fixedStep);

  	// The time a step begins at. TimeAt(Step() + 1) is when the step being run ends, to the bit
  	// the next step's Now() reads.
  	double TimeAt(std::uint64_t step) const
  	{
  		return static_cast<double>(step) * m_fixedStep;
  	}

  	double Now() const
  	{
  		return TimeAt(m_step);
  	}

  	void Advance(std::uint64_t steps = 1);

  	void Restore(std::uint64_t step);
  	...
  };
  ```

  `FastForward`'s loop becomes `m_clock.Advance(to - from)`, `lastBegan` is `TimeAt(Step() - 1)` for whoever
  wants it, the save drops its time, and `SimWorld::FixedStep()` reads the clock's. One hazard comes with
  it: `n * step + step` is not `(n + 1) * step` for 29% of steps, so the six places that take the end of the
  step as `Now() + FixedStep()` must ask the clock instead, or a step and a skip part by a bit:
  `physics/src/PhysicsWorld.cpp:1447`, `dock/src/Docks.cpp:473`, `transit/src/Passage.cpp:192`,
  `transit/src/Portal.cpp:111`, and Manifest's `game/space/src/Cruise.cpp:1204` and `Lanes.cpp:159`. The
  fast-forward suites in both repositories compare a stepped world with a forwarded one and would catch a
  site left behind.
- **Checked:** `build/reviews/modules/time/clock_drift.cpp`, against the built library for the first year and
  the same sum inline to ten: the figures above. The product was the exact count of seconds at every
  checkpoint. The loop's cost and the 29% are from the same run.
- **Effort:** medium, and the developer's call, because it changes state and not only bytes: time's last
  bits move, what is placed by it moves with them, and every pinned world hash in both repositories is
  pinned again. `Clock.h` and `Clock.cpp`, `SimWorld` (constructor, `Step`, `FastForward`, save and load), the
  six sites, `docs/simulation.md`. It is cheapest now, while formats change in place and no player's save
  exists.

### 2. [structure] [medium] Pause and compression sit in the simulation's clock, and nothing sets them

- **Where:** `source/engine/time/include/jettison/time/Clock.h:66-88` and `:97-98` (`Paused`, `Compression`,
  `SetPaused`, `SetCompression`, `ScaledDelta`); `sim/include/jettison/sim/SimWorld.h:351-362`, the world's
  two forwards; `sim/src/Stepper.cpp:27`; Manifest's `apps/manifest/main.cpp:348-349` and `:366-367`.
- **Now:** Nothing outside a test calls `SetPaused` or `SetCompression`, and nothing outside the module
  reads `Paused()` or `Compression()`, so in every run of the shell and of the server `ScaledDelta` returns
  its argument. The one real compression, the server's `--speed`, multiplies beside it:
  `steps.Accumulate(world.Clock().ScaledDelta(elapsed * serve.speed))`. The clock does not heed its own
  pause either: `Advance` and `FastForward` run while paused, by design, so the flag gates only the
  conversion of a frame's real seconds. That is the frame loop's pace, not the simulation's time, and
  `docs/simulation.md:121-123` says as much ("the player's choice, not state, so a save leaves them out"),
  yet it lives in the object the save is written from, behind setters on the deterministic world.
- **Better:** Put the pace where real seconds become steps. `FixedStepAccumulator` takes `SetPaused` and
  `SetCompression`, and `Accumulate(realSeconds)` scales (zero while paused); `Stepper` offers the two to the
  shell; the server calls `steps.SetCompression(serve.speed)`. `SimClock` is then the step and its time and
  nothing else, `SimWorld` loses its forwards, and the question of whether a save keeps a pause cannot be
  asked. The header's line about platforms and vehicles (`Clock.h:82-83`), a game's rule, goes with it.
- **Checked:** `rg 'SetPaused\(|SetCompression\(|\.Paused\(\)|\.Compression\(\)' source ../manifest/source`
  finds `SimWorld.h`'s forwards and `sim/tests/SnapshotTests.cpp:316-325` only; no console command or
  setting in `app` pauses or scales the world.
- **Effort:** small: `Clock.h`, `Clock.cpp`, `FixedStep.h`, `FixedStep.cpp` and their tests, `Stepper`,
  `SimWorld.h`, the lines of `SnapshotTests.cpp`, one line of Manifest's server, and the Time section of
  `docs/simulation.md`.

### 3. [structure] [medium] `Calendar` has no caller, and the game it was written for does its dates by hand

- **Where:** `source/engine/time/include/jettison/time/Calendar.h`, `src/Calendar.cpp` and
  `tests/CalendarTests.cpp`, 258 lines; Manifest's `apps/client/src/ClientModel.cpp:378-382` and
  `tools/console/ManifestConsole.cpp:90` and `:175`.
- **Now:** Nothing in either repository includes `Calendar.h` but its own suite. Manifest's client makes
  the day and the minute it shows from the snapshot's step with a division and an `fmod`, and its console
  divides again. The engine keeps and tests a capability no consumer has asked for, where `AGENTS.md` has
  it provision the gaps a game has shown. `RealClock::Elapsed` and `MaxTick` have no caller outside the
  suite either; the shell keeps its own `m_loopStart` (`app/src/Application.h:451`).
- **Better:** One of two, and it is the developer's choice. Delete the three files, their lines in the
  module's `CMakeLists.txt` and its mentions in `docs/simulation.md`; git keeps them for the day a game
  wants a year and a time of day. Or have Manifest's client use it, so the engine's arithmetic is the one a
  player reads; it should then take the step count or whole seconds, since its header's "exact integer
  arithmetic" begins only after a double has been floored. I would delete: Manifest shows a day and a minute,
  which is four lines.
- **Checked:** `rg 'Calendar|FromSimSeconds|ToSimSeconds'` over both repositories finds the module, its tests
  and the documents; `rg '\.Elapsed\(\)|MaxTick'` over `source` finds the module alone.
- **Effort:** small either way.

## Looked at and sound

- **The suite** builds and passes (`ctest -R '^time$'`, 0.01 s), and the module and its tests compile with
  `-ffp-contract=off` as `DETERMINISTIC` promises.
- **The accumulator** (`build/reviews/modules/time/accumulator_probe.cpp`): 200 million frames at each of
  60, 59.94, 144, 30 and 240 Hz, every frame a tenth longer or shorter at random, against the built library.
  The steps handed out and the remainder kept were the time put in to the sixth decimal of a step, and
  `Alpha()` stayed in [0, 1). Frames of exactly a quarter, a half, one, two and three steps gave exactly
  their steps. The two rounding guards (the remainder held at zero, `Alpha` held below one) were reached
  in none of the two thousand million frames; they cost a line each and are right to stay.
- **The cap**: whole steps over it dropped and counted, the fraction kept, a delta too large for an `int`
  compared before it is converted. The real clock's quarter of a second is 15 steps at 60 Hz, so the
  accumulator's 8 is the limit that binds. What the real clock cuts past its quarter second is not in
  `DroppedTime`, which is right for a held breakpoint. The suite would fail a remainder lost on an
  ordinary frame or at the cap.
- **`RealClock`**: steady, an instant before the last one is no time, and the shell ticks it once before
  the loop so the first frame is not start-up (`app/src/Application.cpp:1655`).
- **Save and load of the clock** as it stands: the bits written are the bits restored
  (`sim/src/SimWorld.cpp:299-300`, `:434`), and a stepped world and a forwarded one read the same time.
- **`Calendar`'s arithmetic**, were it kept: floored division before the epoch, the short last hour, the
  round trip and the carry of fields out of range are each tested and read right.
