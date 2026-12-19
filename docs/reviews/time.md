# Review: time

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The simulation clock keeps one step count through ordinary play, skips and loads. The most useful
change is to test the rounding rules that decide when a journey ends and which economy periods load.

## Findings

### 5. [tests] [medium] The whole-step example passes with both rounding tolerances removed

**Fixed 2026-12-20.**

- **Where:** `source/engine/time/tests/FixedStepTests.cpp:74-84` (the rounding test),
  `source/engine/time/src/FixedStep.cpp:27-46` (`StepsFor`) and
  `source/engine/time/include/jettison/time/FixedStep.h:17-20` (the example).
- **Now:** The test expects 40 seconds at 60 Hz to divide slightly above 2,400. It divides exactly
  to 2,400. Plain ceiling for `Up` and strict equality for `Exact` would pass the suite. A change
  like that could add a step to a passage or refuse a period authored as a whole number of steps.
- **Better:** Use `23.0 / 60.0` seconds at 60 Hz and check both give 23. Test either side of each
  tolerance too. With a one-second step, try 10 plus 0.5 and 1.5 millionths for `Up`, and 10 plus
  5 and 15 billionths for `Exact`. Correct the example in the header.
- **Checked:** Evaluated both divisions in binary64. The second gives `23.000000000000004`.
  Traced `Up` in `source/engine/transit/src/Passage.cpp:170` and `Exact` in
  `../manifest/source/game/world/src/Periods.cpp:21-27`.
- **Effort:** small, in the time tests and header.

### 6. [docs] [medium] The guide puts pacing in the world and shows prediction one step ahead

**Fixed 2026-12-20.**

- **Where:** `docs/simulation.md:177-181,290-295` (stepper and prediction) and
  `source/engine/sim/include/jettison/sim/Stepper.h:12-16` (`Stepper`).
- **Now:** Both guides say the world's clock scales elapsed time. The prediction guide then calls
  `step + Alpha` the time shown. That is the progress used to budget steps. With published snapshots
  9 and 10 and alpha 0.25, the shell draws 9.25, even though the budget has reached 10.25.
  Using the displayed time to calculate the next budget would request an extra step.
- **Better:** Say the caller supplies simulation seconds, equal to elapsed seconds at normal speed.
  Keep the target formula and distinguish the budget from interpolation between published snapshots.
- **Checked:** `source/engine/app/src/Application.cpp:792-803,821-824` chooses the pace and interpolates.
  `source/engine/sim/src/Stepper.cpp:16-29` passes seconds straight through.
  `../manifest/source/apps/client/src/Prediction.cpp:117-124` subtracts the fractional progress once.
- **Effort:** small, in the guide and stepper header.

### 7. [yagni] [medium] The stepper exposes its accumulator just to test the cap

**Fixed 2026-12-20.**

- **Where:** `source/engine/time/include/jettison/time/FixedStep.h:68-76` (`FixedStep`, `MaxStepsPerFrame`),
  `source/engine/sim/include/jettison/sim/Stepper.h:65-68` (`Accumulator`) and
  `source/engine/sim/tests/SnapshotTests.cpp:414-416` (long frame).
- **Now:** The test asks the stepper for its internal cap to decide how many steps it should have run.
  It would pass if the stepper accidentally selected a different cap below 100. The time tests
  always use eight, so they also miss a constructor that ignores a custom cap.
- **Better:** Check the stepper's result against `Time::kMaxStepsPerFrame`. Test a cap of three in
  `source/engine/time/tests/FixedStepTests.cpp:40-52`, including the dropped seconds and remainder.
  Remove the three accessors. Keep `DroppedTime` for Manifest's server.
- **Checked:** Searched both source trees with `rg 'FixedStepAccumulator|MaxStepsPerFrame|Accumulator\('`
  and traced both owners. Neither reads the accumulator's step length. Only tests read the cap or
  borrow the accumulator. No open card in either queue calls for these accessors.
  `../manifest/source/apps/manifest/main.cpp:361-374` sets a custom cap and reports dropped time.
- **Effort:** small, across the time and sim headers and suites.

## Looked at and sound

- The clang-debug build and time suite passed through `scripts/heavy.sh` with CTest at `-j 24`.
  All 11 cases and 1,244 assertions passed. All four time translation units use `-ffp-contract=off`.
- The clock derives boundaries from step indices. Fast-forward advances once before callbacks,
  as the corrected diagram shows. The calendar and world pacing controls are gone.
- The shell primes its steady clock and clamps long frames. The accumulator caps before narrowing
  and keeps the fractional remainder. Manifest scales elapsed time before accumulation.
