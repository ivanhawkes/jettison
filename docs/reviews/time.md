# Review: time

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

The simulation clock and step budget are sound. The most useful change is to let MIDI use the
music clock's own arithmetic so both agree on which notes a jump skips.

## Findings

### 8. [dry] [medium] MIDI recalculates the end of a tempo interval and can play a skipped note

- **Where:** `source/engine/time/src/MusicClock.cpp:52-70,83-86` (`TimeOf`, `Change::PlaceAt`) and
  `source/engine/input/src/MidiOutput.cpp:558-583` (`Plan`).
- **Now:** The clock measures from the tempo change. MIDI repeats both conversions from the point
  where planning resumes. At 120 crotchets a minute from zero, jump to 8 at two seconds. The old
  interval ends at 4, so the clock correctly gives no time for 4. Planning from 45 ms gives an
  end of 4.000000000000001. The strict comparison admits the note at 4 and schedules it at the jump.
- **Better:** Let the clock return the active interval by value, with its original start, place,
  tempo and next change. Share its forward and inverse conversions with `TimeOf` and the planner.
  Test the old interval's exclusive end before rounding to a timestamp. Keep port delay in MIDI.
  A global `TimeOf` lookup alone would select the wrong visit after a backward jump.
- **Checked:** Evaluated both paths in binary64. The split gives 0.09 plus 1.955 × 120 / 60.
  Traced replanning at `source/engine/input/src/MidiOutput.cpp:360-366,443-452`. No device run.
  Add a running part to `source/engine/input/tests/MidiOutputTests.cpp:201`, replan at a cut of
  45 ms with zero port delay and check that only the note at 8 goes out at the jump.
- **Effort:** medium, in time, MIDI output and both suites.

### 9. [bug] [medium] MIDI checks the last clock read even when the helper chose an earlier one

- **Where:** `source/engine/time/include/jettison/time/Clock.h:14-32` (`ReadWithTime`) and
  `source/engine/input/src/MidiSequencer.cpp:136-149,168` (`Receive`).
- **Now:** Each attempt overwrites the same ioctl result. If all eight take over 20 microseconds,
  the helper returns the quickest reading. A failed last attempt can discard a valid batch. A
  failed quickest attempt followed by success can instead use a zero queue time, dating events
  in the future. The monotonic clamp then carries that error into later batches.
- **Better:** Return the queue duration and saved error number together from the callback. Check
  the selected pair and log its saved error before using the duration. Document that the callback
  may run several times and must return all information needed to interpret its reading.
- **Checked:** Traced both outcomes through the retry loop. No ioctl failure observed.
  `source/engine/time/tests/ClockTests.cpp:34-47` checks only that a slow first read is retried.
  Use scripted timestamps to force eight slow reads with the shortest first and opposite statuses
  on the first and last. The other caller, `source/engine/audio/src/JackClient.cpp:313`, returns
  the reading directly.
- **Effort:** small, in the MIDI callback, helper contract and retry test.

## Looked at and sound

- The clang-debug build at `-j 5` and time suite at `-j 4` passed through `scripts/heavy.sh`.
  All 17 cases and 4,882 assertions passed.
- Verified the previous fixes. Tests bracket both rounding tolerances and exercise a custom cap.
  The stepper hides its accumulator and the guide distinguishes prediction from interpolation.
- Stepping, skipping and restoring derive time from the same step count. Manifest scales elapsed
  time before accumulation and reports dropped seconds. The shell primes and clamps its frame clock.
- Tempo edits replace later changes. Reverse lookup selects the latest visit after a backward jump.
