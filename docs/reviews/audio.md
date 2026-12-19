# Review: audio

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

All four earlier fixes are in place. The most useful change is to give a playlist's first transition
the same paired fade as later ones. Starting a list over existing music can still sound three tracks.

## Findings

### 5. [bug] [medium] Starting a playlist over music can play three tracks at once

**Fixed 2026-12-20.**

- **Where:** `source/engine/audio/src/AudioSystem.cpp:1021-1028` (`PlayPlaylist`), `:651-670`
  (`StopMusic`) and `:761-794` (`AdvancePlaylist`).
- **Now:** The old track starts fading for the full requested time before the first piece opens.
  Clearing `m_music` then hides that track from the calculation that shortens the incoming fade.
  A short first piece can already be fading into the second while the original music is loud.
  This breaks the two-track limit in `source/engine/audio/include/jettison/audio/AudioSystem.h:142`.
- **Better:** Separate starting a list immediately from waiting for the current piece to near its
  end. Prepare the first playable piece, bound the common fade by its half-length and any known
  outgoing limits, then call `FadeInto` once. Retire earlier fading tracks before starting a new
  pair. Keep an explicit stop for an empty list.
- **Checked:** In `build/reviews/modules/audio/check.cpp`, started drift, mixed a second, then
  started the chime and docking effect as a list with a one-second fade. After 0.3 s three tracks
  were playing. Drift was still at 0.70 and the chime at 1. The unequal-length test at
  `source/engine/audio/tests/AudioTests.cpp:582-598` starts from silence.
- **Effort:** small, in music transitions and the playlist tests.

### 6. [bug] [medium] A looping entity ignores changes to its bus and falloff

**Fixed 2026-12-20.**

- **Where:** `source/engine/audio/src/SoundSources.cpp:25-44` (`SoundSources::Update`) and
  `source/engine/audio/include/jettison/audio/SoundSources.h:37-41` (`Playing`).
- **Now:** A matching path reuses the source and updates only position and volume. Replacing the
  component with the same file on a muted bus leaves it audible. Changing its distance settings
  also leaves the old attenuation in force until the file changes or the entity disappears.
- **Better:** Store the bus and falloff alongside the path and restart when any of those settings
  changes. Keep position and volume live without restarting. Preserve the single report for an
  unchanged missing file. Test changes to each setting on one entity.
- **Checked:** The scratch probe moved the docking loop from effects to a UI bus muted before
  playback. After both updates the next 1.1 s still peaked at 0.398880. The test at
  `source/engine/audio/tests/AudioTests.cpp:1290-1340` moves and removes the source.
- **Effort:** small, in the source cache and its test.

### 7. [bug] [medium] The mixer can hear an event at full volume before its gain is set

**Fixed 2026-12-20.**

- **Where:** `source/engine/audio/src/EventSounds.cpp:157-169` (`EventSounds::Start`),
  `source/engine/audio/src/SoundSources.cpp:38-40` (`Update`) and
  `source/engine/audio/src/AudioSystem.cpp:997-1009` (`Play` and `PlayFlat`).
- **Now:** Both callers start playback and then set the authored gain. A device can mix the first
  frames between those calls. Even a zero-volume event can produce a short burst. The manual mixer
  tests always apply the gain before pulling any samples.
- **Better:** Pass the initial gain through both play paths, defaulting to unity. Apply the same
  lower bound as `SetVolume` and set it before starting the sound, alongside initial placement.
  Keep `SetVolume` for subsequent changes.
- **Checked:** Traced the order through `build/clang-debug/_deps/miniaudio-src/miniaudio.h:79020-79045`.
  `ma_sound_start` makes the node playable immediately. The timing was not reproduced on a device.
  Check the first mixed block of a muted event with the caller paused just after start.
- **Effort:** small, across the two play signatures, both callers and audio tests.

### 8. [bug] [medium] Music returns a released handle after a track ends

**Fixed 2026-12-20.**

- **Where:** `source/engine/audio/src/AudioSystem.cpp:866-874,1039-1049,1107-1111` (`Release`,
  `Music`, `Stop` and `Update`).
- **Now:** A non-looping piece ending naturally or stopped by handle leaves `m_music` set. A caller
  checking for the empty handle sees music even when all slots are free. The shell avoids that
  mistake by checking `IsPlaying` as well in `source/engine/app/src/Application.cpp:568`.
- **Better:** Clear `m_music` in `Release` when the live handle being retired matches it. Check
  both ways of ending a piece and that releasing a fading predecessor preserves the new handle.
- **Checked:** The probe played the chime once with `PlayMusic` and mixed a second with updates.
  `Playing()` was zero and `Music()` still equalled the original non-empty handle.
- **Effort:** small, confined to slot release and the music tests.

### 9. [docs] [medium] The event sound examples fail to load

**Fixed 2026-12-20.**

- **Where:** `docs/audio.md:291,302,331` (event definitions) and
  `source/engine/audio/src/EventSounds.cpp:18-23` (`RegisterTypes`).
- **Now:** All three examples use `Effects` or `Ui`. The registered names are lower case and the
  YAML reader requires an exact match. Copying the examples stops the shell at definition loading.
- **Better:** Use `effects` and `ui` as in `source/engine/audio/tests/AudioTests.cpp:1143-1148,1267-1269`.
  Also remove the obsolete open item at `docs/audio.md:395-397` pointing to former finding 4.
- **Checked:** The probe loaded the first example through `DefinitionRegistry`. It refused
  `Effects` on line 4. Traced the exact comparison in `source/engine/reflect/src/Reflect.cpp:303-306`
  and the refusal in `source/engine/serialise/src/YamlArchive.cpp:591-593`.
- **Effort:** small, documentation only.

## Looked at and sound

- The clang-debug build and audio suite passed through `scripts/heavy.sh` with CTest at `-j 24`.
  The scratch probes used the same wrapper and debug libraries.
- Listener rotation stays on the frame thread. The suite checks roll, distant placement and a
  moving listener on the null device. Failed initialisation unwinds the completed stages.
- Missing intermediate tracks leave both fades paired. Direct MP3 playback skips the length scan
  and a playlist opens its successor ahead. Removing a loose looping FLAC in the probe ended it
  with one problem and silence. Pack and loose mixes match in the suite.
- The shell places clip sounds at their player as decided in `docs/decisions.md:1033-1036`.
  Sequence events stay flat. Ground filters simulation events by vehicle. No direct audio header
  use or sound definitions surfaced in the local Manifest source.
