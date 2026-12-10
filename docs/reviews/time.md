# Review: time

Reviewed at `09e287c9`, 2026-12-10, by Sol at high effort.

The clock now derives time from the step count, and the accumulator keeps the interpolation remainder
when it sheds work. The most worthwhile change is to put pause and speed with the code that budgets steps
from elapsed time, so the world's clock can hold just the fixed step and its count.

## Findings

### 2. [structure] [medium] Pause and compression belong to the step budget

**No longer holds 2026-12-10:** SimClock's pause, compression and `ScaledDelta` went with the DRY and
YAGNI audit (Y3); the world's clock holds only the step and its count, and Manifest paces its own
server loop.

- **Where:** `source/engine/time/include/jettison/time/Clock.h:84-115` (`SimClock` pacing API and state),
  `source/engine/sim/include/jettison/sim/SimWorld.h:386-397` (forwarding methods),
  `source/engine/sim/src/Stepper.cpp:25-29` (`Accumulate`), and
  `../manifest/source/apps/manifest/main.cpp:362-381` (`RunServer`).
- **Now:** The setters have only test callers. The shell always scales by one, and Manifest applies its
  `--speed` before calling `ScaledDelta`. A pause affects the conversion of elapsed time into steps.
  Explicit steps, fast-forward and save restoration operate independently of it. Each paced caller
  has an accumulator already, yet the world owns the pace and presents it as part of its API.
- **Better:** Let the accumulator own pause and rate, and take elapsed seconds at `Accumulate`. Let
  `Stepper` expose the pace to a shell that needs it, and set Manifest's `--speed` on its accumulator.
  Remove the forwarding methods and move the pause and compression tests to the step budget. Keep explicit
  steps available while the budget is paused. Describe pause and rate as pacing in `docs/simulation.md`.
- **Checked:** Traced the setters, getters and `ScaledDelta` in both checkouts. The live pacing paths
  are the shell's `Stepper` and Manifest's server. The sim suite's `SnapshotTests.cpp:414-426` covers
  the current pause, rate and cap behaviour.
- **Effort:** small, across `time`, `SimWorld`, `Stepper`, the server loop and the pacing tests and docs.

### 3. [structure] [medium] The engine ships a calendar with no consumer

**Fixed 2026-12-10.**

- **Where:** `source/engine/time/include/jettison/time/Calendar.h:8-65` (`Date` and `Calendar`),
  `source/engine/time/src/Calendar.cpp:48-91` (construction, conversion and formatting),
  `../manifest/source/apps/client/src/ClientModel.cpp:432-436` (`MakeScreen`), and
  `../manifest/source/tools/console/ManifestConsole.cpp:90-93` and `:175-178` (`Days` and `Minutes`).
- **Now:** Only the calendar's own tests include its header. Manifest's client shows a day and minute
  from the snapshot step, and its console reports durations. The SDK maintains about 250 lines of
  calendar API, conversion and tests for a year and date model without an engine or game caller.
- **Better:** Remove the calendar, its tests, and its entries in CMake and `docs/simulation.md`. Keep
  Manifest's display conversions where they are. A real date consumer would give a shared calendar
  concrete requirements for the epoch, granularity and representation.
- **Checked:** Searched both source trees for the header, type and conversion methods, and read the
  client and console conversions. The calendar tests cover rollover, negative dates and short days.
- **Effort:** small, confined to the time target and its feature document.

### 4. [docs] [medium] The fast-forward guide still describes a clock loop over every skipped step

**Fixed 2026-12-10.**

- **Where:** `docs/simulation.md:252-263` (fast-forward flowchart) and
  `source/engine/sim/src/SimWorld.cpp:245-268` (`FastForward`).
- **Now:** The diagram still tells a host author to expect clock work proportional to the number of
  skipped steps. The clock advances by the whole count with one addition and derives the last step's
  start from its index. This is part of what makes skipping multi-day cruises cheap.
- **Better:** Show one advance to `to` before the callbacks, and say that the cost of the skip comes
  from finding the next due step and running the systems' callbacks.
- **Checked:** Read the current clock advance, the fast-forward caller and the diagram. The sim suite
  compares stepped and skipped saves at each boundary across 40,000 steps.
- **Effort:** small, in the fast-forward guide.

## Looked at and sound

- The locked `clang-debug` build passed. The locked `time` suite passed 21 cases and 1,266 assertions,
  and the locked `sim` suite passed. All six time translation units use `-ffp-contract=off`.
- The previous drift finding is fixed. `ClockTests.cpp:90-105` checks eight 0.1-second steps, a batch
  and a restored year. The world saves the count and step length and checks the length before loading.
  Physics, docks, passages, portals, and Manifest's cruise and lane placement all use the clock's exact
  next boundary, as required for the settled bit-for-bit skip behaviour. The Manifest checks were by source
  inspection.
- The accumulator keeps the fraction on a capped frame and checks the whole-step count before narrowing
  it. The shell primes its steady frame clock before the loop and clips long frame deltas before they reach
  the accumulator.
