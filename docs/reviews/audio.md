# Review: audio

Reviewed at `8f4b41d4`, 2026-12-09, by Sol at high effort.

The manual mixer tests exercise bus gains, spatial placement, event mapping and playback from packs.
The first change should put the listener's orientation entirely on the frame thread so that moving the
camera cannot race the device mixer.

## Findings

### 1. [bug] [high] Updating the listener races the device mixer

**Fixed 2026-12-10.**

- **Where:** `source/engine/audio/src/AudioSystem.cpp:766`, `AudioState::Place`, and `:975`,
  `AudioSystem::SetListener`. The shell calls the setter each frame in
  `source/engine/app/src/Application.cpp:1508`, `UpdateAudio`.
- **Now:** `SetListener` writes miniaudio's `worldUp` as an ordinary three-float vector. The device
  thread reads the same vector to build the pan basis for every positioned sound. Camera roll changes
  the vector, and the main thread still writes it every frame when the camera is stationary. The
  concurrent access is undefined behaviour during normal playback on both device backends.
- **Better:** Keep the listener's inverse rotation beside its position in `AudioState`. In `Place`,
  subtract the listener's position and rotate that displacement into its axes in double precision,
  then send the float position as `ma_positioning_relative`. Keep miniaudio's listener fixed. Check
  that roll swaps the expected channels, and run a moving-listener case with the null device under
  ThreadSanitizer. The current device test only checks two calls are refused (`AudioTests.cpp:954`).
- **Checked:** `build/reviews/modules/audio/probe.cpp` looped a positioned effect on the null backend
  while rolling the listener. ThreadSanitizer reported the write from `SetListener` at pinned miniaudio
  0.11.26's `miniaudio.h:52217` against the mix read at `:53169`. The same probe with a fixed listener
  and no setter calls ran clean. The relative-position branch at `:52593` uses the supplied vector.
- **Effort:** small. Placement, the listener setter, their tests and `docs/audio.md:98`.

### 2. [bug] [medium] Skipping a missing playlist track can break the next crossfade

**Fixed 2026-12-10.**

- **Where:** `source/engine/audio/src/AudioSystem.cpp:642`, `AudioState::StartMusic`, and `:676`,
  `AudioState::AdvancePlaylist`.
- **Now:** `StartMusic` starts fading the outgoing track and clears `m_music` even when opening the
  candidate failed. The next valid track clamps its own fade to half its length, but the outgoing
  track already has the longer stop scheduled. The gains can add well above the intended crossfade.
  This breaks the paired fade and half-length limits in `docs/audio.md:81-88`.
- **Better:** Return a failed start before changing the outgoing track. Let `AdvancePlaylist` erase
  failed candidates, then commit both fades with the same clamped duration when a candidate opens.
  In the missing-track test, start the transition with more than half the successor's length still
  left in the outgoing track. Assert both gains and the outgoing track's stop time.
- **Checked:** `probe.cpp` used the shipped 1.1 s effect and 0.45 s chime with a 0.5 s crossfade.
  At 0.25 s into the transition the chime was at full gain. With a missing file between them, the
  effect was still playing at 0.444 gain. With the two valid files alone, the effect had stopped.
  The existing missing-file test starts the fade only 0.1 s from the end (`AudioTests.cpp:463`).
- **Effort:** small. The music start path and one playlist regression test.

### 3. [resilience] [medium] Failed audio start-up can leave a live mixer behind

**Fixed 2026-12-10.**

- **Where:** `source/engine/audio/src/AudioSystem.cpp:499`, `AudioState::AudioState`, `:579`,
  `AudioState::~AudioState`, and `:846`, `AudioSystem::AudioSystem`.
- **Now:** The constructor acquires the log, resource manager, mixer and buses. A failing `Check`
  during construction skips `~AudioState`, the only place that releases them. The device has already
  started by the time the first bus is made. If bus creation fails, the device can keep calling the
  mixer at an address the failed construction has freed.
- **Better:** Make an empty `AudioState` first, then do fallible initialisation through the owned
  object. Record a successful log initialisation as well as the stages already tracked. Its destructor
  can then unwind every completed stage in dependency order. Inject a failure after two buses have
  been made and check that initialisation can be retried with no leaked resources.
- **Checked:** `build/reviews/modules/audio/init.cpp` made the third bus return `MA_OUT_OF_MEMORY`.
  LeakSanitizer found 1,182,495 bytes still allocated with `Output::None`. The threaded consequence
  follows from `ma_engine_init` starting the device at `miniaudio.h:78027` and `ma_engine_uninit`
  stopping it at `:78077`. The injection ran with no device.
- **Effort:** small. Audio initialisation, teardown and a fault-injection test.

### 4. [speed] [medium] An MP3 without a frame count is scanned before playback can start

**Fixed 2026-12-10.** For `PlayMusic` and the coverage, and for playlists: each piece is opened on
miniaudio's job thread as the one before it starts (`AudioState::NextReady`), its length found there,
so the update that starts it reads nothing more; the list's first piece is opened by `PlayPlaylist`.

- **Where:** `source/engine/audio/src/AudioSystem.cpp:642`, `AudioState::StartMusic`, and `:702`,
  `AudioState::Start`. `docs/audio.md:203-209` describes reads as the music plays.
- **Now:** miniaudio's stream initialisation asks for the duration before returning. For MP3s without
  a frame count in their metadata, it walks every encoded frame, then seeks back to fill the initial
  playback buffer. The caller waits for that work, including when `Update` starts a playlist track.
- **Better:** For `PlayMusic`, pass `MA_SOUND_FLAG_UNKNOWN_LENGTH` because this path has no scheduled
  transition. For playlists, prepare the next stream and its duration off the frame thread before
  the transition is due. An unknown duration already falls back to advancing at the end of the track.
  Cover a valid MP3 with no frame count using the VFS byte counter and document when a scan happens.
- **Checked:** `probe.cpp` opened two four-minute, 192 kbit/s MP3s on the null device. The file without
  a Xing/Info header was 5.76 MB and read 7.78 MB in 4.4 ms before returning. The tagged control and
  the untagged file with the flag injected each read 197 kB in 1.8 ms. miniaudio's wait and scan are
  at `miniaudio.h:72179`, `:73486` and `:96531`.
- **Effort:** small for direct playback and coverage. Medium if playlists prepare tracks ahead of time.

## Looked at and sound

- The `clang-debug` build and `audio` suite passed through `scripts/heavy.sh`.
- Slot reuse invalidates old handles. The suite checks master and bus gain, pan, distance falloff
  and equivalent output far from the origin.
- The VFS tests in the audio suite cover directory and pack mix parity, a replaced or removed loose
  stream and the continued playback of an unlinked pack. Older compressed packs inflate a sound once.
- Clip events use the clip player's transform, as decided in `docs/decisions.md:941`. Sequence names
  stay separate and play flat. The shell and the mount tests use the public headers. The local Manifest
  client reaches audio through the shell and has no direct audio-header includes or sound definitions.
