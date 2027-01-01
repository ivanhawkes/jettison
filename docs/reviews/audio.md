# Review: audio

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All five fixes from the last review are in place. The most useful change is to make the return
from stretched music to normal playback independent of what was in the output buffer.

## Findings

### 10. [bug] [medium] Returning to normal tempo mixes in old buffer contents

- **Where:** `source/engine/audio/src/ClockedMusic.cpp:173-190,290-306` (`Step`, `HearStretched`).
- **Now:** When the stretcher has the whole mix, the first step with `m_wants` false still starts
  with `m_share == 1`. It skips resampling and advancing `m_at`. Then the blend lowers the share
  before reading each sample, so it mixes whatever was in the destination into the music.
  The next step also starts the ordinary track up to 64 frames behind.
- **Better:** Produce and advance the ordinary track whenever the share is below one or is about
  to fall. Compare the whole transition with two differently prefilled buffers and check the
  file position with a ramp. Keep the game's stretcher interface as decided in `docs/decisions.md:2016-2021`.
- **Checked:** `build/reviews/modules/audio/check.cpp` fed a constant 0.4 through the suite's
  half-volume stretcher at 1.25 times tempo, then returned to normal. The first falling block
  ended at 0.186667 with a zero fill and 0.253332 with ones. Both should give about 0.213333.
  `source/engine/audio/tests/MusicTests.cpp:616-651` checks recovery well after the handover.
- **Effort:** small, in the step and music tests.

### 11. [resilience] [medium] JACK never retries a failed connection while the port remains visible

- **Where:** `source/engine/audio/src/JackClient.cpp:151-174,265-292` (`Update`, `Join`).
- **Now:** Finding the port sets `m_joined` before the connection attempt. If JACK refuses the
  connection, the warning is logged but every subsequent poll skips the attempt. A returning
  card can stay silent until it disappears again or the client restarts.
- **Better:** Keep presence for `LiveInputState` and track successful connection separately.
  Retry a failed join at the existing poll interval, logging once per failure spell. After success
  or `EEXIST`, leave manual patchbay changes alone until the port disappears.
- **Checked:** Traced both directions through `Join`. The fake at
  `source/engine/audio/tests/FakeJack.cpp:148-154` can be made to refuse the first connection
  with both ports present. Check recovery alongside the manual disconnect in
  `source/engine/audio/tests/JackTests.cpp:93-114`. No live server was used.
- **Effort:** small, in the client, fake server and JACK tests.

### 12. [bug] [medium] World tag loops start without their 50 ms fade

- **Where:** `source/engine/audio/src/EventSounds.cpp:311-348` (`UpdateLoops`) and
  `source/engine/audio/src/AudioSystem.cpp:3602-3617` (`StartPlaced`, `PlayFlat`).
- **Now:** Both kinds of loop fade out, but only the positioned one gets a fade on entry.
  Holding a world tag starts the flat loop at its authored gain. A hum that starts away from
  zero can click each time the tag returns. This breaks the promise in `docs/audio.md:636-637`.
- **Better:** Give flat playback the same optional fade and apply it before `Begin`. Pass
  `kFadeSeconds` for world loops. Share the fade setup with positioned playback.
- **Checked:** Traced both starts. `source/engine/audio/tests/AudioTests.cpp:1604-1620,1652-1657`
  uses a constant signal but takes peaks over 1.2 seconds. Compare the first few milliseconds
  with the level after 50 ms for both starts.
- **Effort:** small, across the play interface, event loops and their test.

## Looked at and sound

- The clang-debug build at `-j 5` and the audio suite at `-j 4` passed through `scripts/heavy.sh`.
- Starting a playlist cuts earlier fades and bounds the incoming pair. Releasing a predecessor
  preserves the current music handle. Releasing the current piece clears it.
- Entity loops restart on bus and falloff changes. Event and entity gains precede playback.
  The documented event examples use the registered lower-case bus names.
