---
title: 'Doppler, vehicle sounds and occlusion'
description: 'What audio still lacks'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies: null
    references: null
---

What audio still lacks: Doppler, a vehicle's own sounds, and occlusion.

<!--more-->

Built on 2026-12-24, with what audio had before it: files read a range at a time, music that crossfades,
playlists, and lines of dialogue.

## What was built

- **Doppler.** `AudioSystem::SetVelocity` and `SetListener` take velocities in the frame, in double; the pitch
  is shifted by the two's closing speed along the line between them, an octave at most, scaled by `SetDoppler` for a
  sound and `SetDopplerFactor` for all. `SimProxyComponent::velocity` is worked out from the two newest snapshots as
  the proxies are synced, a jump given no speed, and `Scene::CarriedBy` and `CameraCarriedBy` say how fast an entity and
  the listener go; the engine's camera rigs name what they follow as the pose's `carrier`.
- **Driven sounds.** `Audio::DrivenSound`, a definition under `defs/driven-sounds` of a loop's layers, whose volume and
  pitch follow `DrivenSoundComponent::drive`, played by `Audio::DrivenSounds`. Under it, for every sound: `SetPitch`,
  volumes that ease as a bus's do, a fade in on `Play` and out on `Stop`, and a loop at no volume that rests until it has one.
- **Muffling and occlusion.** `SetMuffle` for a sound and `SetBusMuffle` for a bus, by a filter node of the
  engine's own; `SetOcclusion` and `SetObstruction`, which muffle a sound while something stands before it, asked about four
  sounds an update, each in turn and the nearest first. The shell answers by one ray through the snapshots
  (`App::Obstruction`), and gives a game its mixer (`Shell::Audio`).
- **The consumer.** The ground sample's rover has an engine, its loops made by `scripts/make-sample-sounds.py`.

## What was decided

Where velocities come from, why the shift and the filter are the engine's and not miniaudio's, and why one ray:
[decisions](../../../decisions.md#audio). An entity's sound is occluded and shifted unless it says otherwise, an event's
occluded only if it says so, and a voice never shifted, since its face follows the seconds mixed. How far sound carries is
the game's: the engine has no rule for a vacuum.

Nothing in the simulation changed: no component, snapshot, save or hash. No Linux-only code was added.

## Exit criterion, as met

- The `audio` suite, on no device and in samples: the pitch for ten pairs of velocities; a jumping origin and one a
  hundred million kilometres out the same samples as a still one; no shift from a teleport or a cut; a driven sound's
  layers' levels and pitch at rest, half way and full; no step between samples past the waves' own as a loop starts with a fade, stops, rests,
  resumes and changes; the filter's effect at 200 Hz and 6 kHz; the budget, the order and the turn of
  what is asked. ThreadSanitizer finds nothing as all of it is set while the null device mixes.
- The `scene` suite: a proxy's velocity, through jumps, changes of speed and of frame; what an entity and a camera
  are carried by.
- The `sample-ground` suite: the rover heard from the roadside passes at 12 m/s with the shift Doppler has for it, and is
  quieter and duller behind a wall.
- Not measured: the cost of the filter nodes and of the rays, which are counted and bounded at four a frame.

**Feature doc:** [audio](../../../audio.md).
