# Review: acoustics

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

The signal processing stands apart from the mixer, and the tests measure what a listener hears.
The first fix is to bound a wall's delay when a reflection starts or wakes in a large room.

## Findings

### 1. [bug] [high] A wall coming into range can make the mixer read before the delay line

**Fixed 2026-12-31.**

- **Where:** `source/engine/acoustics/src/Reflections.cpp:53-65,125-146,155-170` (`Begin`, `Give`)
  and `source/engine/audio/src/AudioSystem.cpp:3030-3038,3063-3074` (`Images`, `GiveToEars`).
- **Now:** A distant wall gets zero gain but keeps its full delay. `Begin` copies that delay into
  both starting values, including after silence. If a camera cut brings the wall within range by
  less than 480 frames, `Give` eases from the old delay as the gain rises. It can read before
  all three arrays on the first block with sound.
- **Better:** Use one bounded delay in both `Begin` and `Give`. In `Images`, keep the full distance
  for attenuation and cap the final delays after adding each ear's time. Test a cut across the limit
  on the first sounding block and again after silence.
- **Checked:** Traced `source/engine/audio/src/ReflectionNode.cpp:58-76,122-136`. Calculated for a
  silent aim at 8,300 frames followed by an audible one at 8,000, about a metre nearer the wall.
  With 128 frames the first delay is 8,299.94. The unsigned index starts at 8,192 minus 8,299.
  The suite checks a fixed delay up to 8,062. I did not run the cut under a sanitiser.
- **Effort:** small, in reflections, audio's wall calculation and their tests.

### 2. [speed] [medium] Silent reflections clear 192 KiB every 128 frames per voice

- **Where:** `source/engine/acoustics/src/Reflections.cpp:46-65,79-96` (`Begin`, `Process`) and
  `source/engine/acoustics/include/jettison/acoustics/Reflections.h:47-52` (idle contract).
- **Now:** Once the quiet count reaches 8,192, every silent block calls `Begin` again. That clears
  three doubled lines on the mix thread, even when already empty. A held voice between sounds
  incurs at least 375 such clears a second at 48 kHz.
- **Better:** Clear the history once on entering silence. Split out the cheap step that sets the
  current aims so a sound returning after the listener moved still starts in the right place.
- **Checked:** Counted stores from the line sizes and traced held voices through
  `source/engine/audio/src/ReflectionNode.cpp:117-141`. The silence test checks output alone.
  Compare a long silent stretch followed by a click with a fresh voice at the latest aims.
  The byte count is calculated, elapsed time unmeasured.
- **Effort:** small, confined to reflections and its tests.

### 3. [bug] [medium] A one-frame block at a zero crossing can end a ringing mode

- **Where:** `source/engine/acoustics/src/Modes.cpp:38-68` (`Modes::Process`) and
  `source/engine/audio/src/ModesNode.cpp:112-124` (`ModesNode::Process`).
- **Now:** The quiet check looks at the current output and latest mode sample. A single quiet
  frame can discard the previous sample and delayed input that drive the very next frame.
  The mixer then skips the rest of the ring until more input arrives.
- **Better:** Require the full filter state to be quiet before clearing it, including both mode
  samples, both input samples and both low-pass stages. Make an empty span leave the state intact.
- **Checked:** Evaluated the recurrence for a 12 kHz mode at 0 dB, 0.03 s, with no direct path.
  A unit impulse gives 0.00477, effectively zero, then −0.00950. Give the second frame alone and
  it returns false, losing the third. `source/engine/acoustics/tests/ModeTests.cpp:88-108` splits
  at 100 frames. Add the same comparison at one frame with this mode.
- **Effort:** small, in modes and its tests.

### 4. [bug] [medium] A resting sound can wake with the previous air's filter

- **Where:** `source/engine/acoustics/src/Air.cpp:130-138,173-176` (`AirFilter::Process`) and
  `source/engine/audio/src/AudioSystem.cpp:2520-2578,3157-3171` (`Rest`, `Wake`, `SetAir`).
- **Now:** The cache identifies air by address, contrary to the ownership rule in the coding
  standards. A detached sound keeps its filter while old air tables are retired. If a later table
  reuses that address, a sound waking at the same distance keeps the old taps until the distance
  changes by over 2% or the air changes again.
- **Better:** Store the three values of `AirState` with the table and cache that key by value,
  or use a generation as `Ears::Id` does. Keep the existing crossfade on a change.
- **Checked:** Traced the live lookup at `source/engine/audio/src/AudioSystem.cpp:926-935`.
  Address reuse was not observed. Test deterministically by replacing an optional table in place
  at fixed distance and comparing the settled output with a fresh filter in the new air.
- **Effort:** small, in the air header, implementation and tests.

### 5. [dry] [medium] Air and ears duplicate the convolution loop and its padding rule

- **Where:** `source/engine/acoustics/src/Air.cpp:44-60,150-164` and
  `source/engine/acoustics/src/Ears.cpp:126-145,352-364` (both `Convolve` functions and callers).
- **Now:** Both kernels sum four vectors at a time and finish a full group past a short block.
  Each caller separately sizes its scratch space for that overrun. A change to the vector loop
  has to keep both sets of buffers in step.
- **Better:** Put one private kernel beside `Four.h` with a compile-time channel stride and a span
  of active taps. Keep the fixed extent for ears and derive the spare space from one group size.
- **Checked:** Searched both repositories for `Convolve` and `kFours`. These two loops differ only
  in tap count and stride. Check short final blocks in both suites and compare the mix benchmark
  before and after to preserve the fixed-size optimisation.
- **Effort:** small, private to acoustics.

## Looked at and sound

- The clang-debug build at `-j 5` and acoustics suite at `-j 4` passed through `scripts/heavy.sh`.
  All 30 cases and 15,111 assertions passed.
- The reverb tests check octave decay, echo density, spectral unevenness and stereo separation
  for both line counts. Room estimates agree with the independent Eyring calculation.
- The ear tests compare the dummy head with measured timings and levels, exercise all four heads
  and check changes of head during playback. Manifest has no direct acoustics caller.
