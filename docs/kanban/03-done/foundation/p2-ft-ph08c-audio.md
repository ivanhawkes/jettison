---
title: 'Audio'
description: 'Phase 8c'
date: '2026-11-12'
author: Ivan Hawkes
params:
    completionDate: '2026-11-12'
    due: null
    dependencies: null
    references:
        - p2-ep-ph08-ui-audio-and-persistence
---

Phase 8c, audio.

<!--more-->

## Work

Done 2026-11-12. miniaudio out of the planned set, linked privately by `audio`. `Audio::AudioSystem`
(`audio/AudioSystem.h`, [architecture](../../../audio.md)): sounds read through the VFS, so a mod's
mount shadows one, a short sound decoded whole as it starts and music streamed from FLAC a page at a
time; five buses as miniaudio sound groups, master over music, effects, UI and voice, their volumes
in the settings (`audio.<bus>`) and set by the console's `volume`; positioned sources with inverse
falloff, placed relative to the listener in float each frame as rendering is camera-relative, the
listener the active camera; output to the device, to miniaudio's null backend (when no device opens,
with `--no-sound`, and in the headless run), or to none, mixed on the caller's thread (`Mix`) the
same every run, for the tests. Simulation events map to sounds as data: `Audio::EventSound`
definitions under `defs/sounds` name an event type by its Reflect name, a sound, a bus and the
event's entity field it is placed at, checked against Reflect as `Audio::EventSounds` is made; the
shell's docking and trading events are registered by name, and the events about the player's ship
are played, placed where presentation shows their entity. `Audio::SoundSources` plays the
presentation world's `SoundComponent`s from their world transforms. The sample game's sounds,
synthesised by `scripts/make-sample-sounds.py` so nothing in them is anyone else's: a trade filled
and refused on the UI bus, the clamps closing and letting go on the effects bus, the station's hum,
and *Drift*, 32 s of music in a loop (1.2 MB of FLAC); `.flac` goes through Git LFS.

## Exit criterion

Met: the app suite docks a ship in a port and undocks it, and plays the steps' `ShipDocked` and
`ShipUndocked` through the shipped definitions, each once on the effects bus and heard from the
station's side. The audio suite streams the music past its end and loops it, silences a bus, places
a sound by side and by distance (a tenth of the gain at ten times the minimum distance) and
identically with the listener 1.4 × 10¹¹ m from the origin, refuses a definition naming an event or
a field that is not there, and starts, moves and stops a presentation entity's sound. In the render
test, under ASan, the trade stage's answer plays on the UI bus through the null backend, and the run
fails on any warning from the audio or any sound that would not play. In the shell on the desktop,
through the machine's own device, the music, the station's hum, both trade answers, and the clamps
closing and letting go were all heard.
