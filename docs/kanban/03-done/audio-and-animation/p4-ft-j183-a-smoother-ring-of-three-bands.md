---
title: 'A smoother ring of three bands'
description: 'And the acoustics in a module of their own'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references:
        - p4-ep-j180-environmental-audio-of-our-own
---

The lows decay by themselves, no pitch outlasts the rest, and a slow machine has a smaller ring.

<!--more-->

## Built

- **`source/engine/acoustics`**: a module of signal processing alone. `Reverb` came out of the audio module into it, and its tests are the measures: each octave's decay, unevenness,
  when the echoes run together, left against right, and any block length.
- **`low` beside `bright`** in a [room's definition](../../../audio.md#rooms), so lows, middle and highs die away each in their time. The sample's tunnel and cave have 1.2, a best guess; their loudness is what it was.
- **A matrix that turns** slowly, so no pitch stays favoured.
- **Whole blocks, four lines at once:** 6.1 µs for 10 ms, where the ring before took 26 and the trial 37.
- **[Eight lines everywhere](../../../environmental-audio.md#what-is-built)** and no setting: with two more all-passes the measures tell them from sixteen by half a decibel at most.
- **The rooms' volume**, `audio.rooms` in the settings and `volume rooms` in the console: 1 as the definitions have it.

**Done when** the decay is within 15 % in every octave from 125 Hz, the unevenness under 7.5 dB, and the time under 40 µs, or 15 with 8 lines. By ear, blind: told from today's, and liked better, on a voice and an engine.

**Met by measure** in the tunnel and the hangar. A cabin of a quarter of a second misses in its lowest octave alone, by a fifth.
**By ear**, the user on 2026-12-28, with pairs on two voices and footsteps: "The voices sounded good, as did the new echoes. The playback cpu cost is fantastic." It was not a blind test, and nothing was said of eight lines against sixteen.

## Why

Tried outside the engine, it brings the worst octave's decay from 59 % out to 13 %, and the late ring's unevenness from 8.9 dB to 7.1, for 11 µs.
The research, with its sources and what was tried: [environmental audio](../../../environmental-audio.md#where-our-reverb-stands). How to judge by ear is [there too](../../../environmental-audio.md#how-to-judge).
