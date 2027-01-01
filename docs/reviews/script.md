# Review: script

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All three earlier fixes hold. The most useful change is to return the outcome of an input call
directly so Manifest can tell a genuine zero score from a failed call without inspecting every script.

## Findings

### 10. [structure] [medium] Scoring one trade requires two reports on every loaded policy script

- **Where:** `source/engine/script/src/ScriptHost.cpp:1459-1509,1598-1611` (`Input`, `WithScripts`,
  `Scripts`) and `../manifest/source/game/policy/src/TradeScripts.cpp:38-44,69-84` (`FailuresOf`, `Score`).
- **Now:** A trap, a stopped script and a successful zero all return 0. Manifest needs to tell them
  apart. For each offer it copies every script's status, including names and last trap messages,
  finds the scorer, calls it and normally repeats the whole lookup to compare counters. A nested
  call cut short by its caller's deadline changes neither counter and looks like a successful zero.
- **Better:** Return an optional double from the operation that runs the input. Keep the zero fallback
  in `WithScripts` for considerations. Let `Score` consume the optional directly and delete `FailuresOf`.
  Keep the full report for the console. Test zero, a trap and a cut call separately at the host.
- **Checked:** Traced the offer loop in `../manifest/source/game/policy/src/Policy.cpp:1394-1411`.
  `../manifest/source/game/policy/tests/TradeScriptsTests.cpp:276-288` distinguishes zero from failure.
  Its scorer asks only for facts, so the nested case concerns the host alone. No timings measured.
- **Effort:** medium, across the host API, its tests and guide, and Manifest's policy module.

### 11. [bug] [medium] A nested input can return an answer after its caller's deadline

- **Where:** `source/engine/script/src/ScriptHost.cpp:351-364,377-392` (`Watchdog::Disarm` and `Watch`)
  and `source/engine/script/tests/ScriptTests.cpp:256-298` (nested deadline).
- **Now:** Only the polling thread marks the inner call cut. If the inner call finishes between the
  outer deadline and the next poll, disarming stops the parent but returns the inner answer to the
  game's callback. The same call returns zero if the watchdog wakes first. At three levels the
  return check also misses an expired grandparent while the immediate parent still has time.
- **Better:** Under the lock, use one deadline check for polling and return. Check all ancestors
  before popping the call. Give its own expiry precedence, otherwise discard its answer if any
  ancestor expired and propagate the cut as calls unwind. Test both orders with supplied times.
- **Checked:** In `build/reviews/modules/script/deadline.cpp` I ran the suite's nested case with a
  3 ms limit and two 2 ms waits. The callback received 2 where line 286 expects 0. The outer call
  stopped and the inner stayed usable. The original test gives the 5 ms poll 40 ms to intervene.
- **Effort:** small, in the watchdog and deadline tests.

### 12. [simplify] [medium] Scripts that only answer inputs keep an unused handler instance

- **Where:** `source/engine/script/src/ScriptHost.cpp:1260-1280,1471-1475,1520-1526,1622-1632`
  (`Load`, `Input`, `Call`, `SetStore`) and `../manifest/source/game/content/src/PolicyScripts.cpp:25-28`
  (`ReadPolicyScripts`).
- **Now:** Manifest requires each policy script to answer one input and have no handlers. Loading
  still creates a permanent instance with a 64 KiB host heap. Every score runs on a separate fresh
  instance without that heap. The unused heap can make an otherwise sufficient page limit fail.
- **Better:** For definitions with inputs and no handlers, validate exports on a temporary instance
  with no heap. Make the persistent instance on the first explicit `Call` if needed. Skip absent
  instances on store restoration. Keep the existing heap check for event handlers and test both
  paths at one page.
- **Checked:** Both event fixtures declare one initial page. In the scratch probe at
  `build/reviews/modules/script/deadline.cpp:1412-1429` I registered only the doubled input.
  Both returned 42 with two pages and both refused one page for lack of 65,536 bytes for the heap.
  The existing one-page refusal at `source/engine/script/tests/ScriptTests.cpp:348-352` uses a
  module for direct calls. Manifest's default allowance of 16 pages fits these fixtures.
- **Effort:** medium, in instance creation, reset after a trap or load, and the script suite.

## Looked at and sound

- The clang-debug build at `-j 5` and both `script` and `script_read_kept` at `-j 4` passed through
  `scripts/heavy.sh`. The two scratch probes used the same wrapper.
- Mixed layout identifiers fail in either order. Both languages deliver the 9,000-element event.
  A failed reload remembers the stamp from before the read and retries a build completed during it.
- Checked sender replacement in nested orders, snapshot reads and key restoration against the
  session, shell and Manifest's server and journal. Fresh input instances keep no earlier score.
