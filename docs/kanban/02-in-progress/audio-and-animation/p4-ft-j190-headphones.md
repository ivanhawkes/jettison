---
title: 'Headphones'
description: 'Sound outside the head, as a choice'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j180-environmental-audio-of-our-own
---

With headphones on, a voice behind is behind.

<!--more-->

## Built

- **[Headphones](../../../audio.md#headphones)**: `SetHeadphones`, by which each placed sound comes to the two ears as a head has it, as a filter of 64 taps and a delay for each ear, blended between the sides measured. Off unless chosen: the setting `audio.headphones`, and `headphones on` or `off` in the console, which saves it.
- **The data is SADIE II's**, subject D1, a KU100 dummy head: Apache 2.0 by its own page and by its archive's record, read on 2026-12-29. `assets/audio/ears.bin` is 122 KB of it, made by `scripts/make-ears.py`, with its terms and what was changed beside it.
- **What goes through it** is the placed sound itself, from the door where it comes by one, and through the shell where a helmet is worn. The rings, the structure, the wearer's own voice, what is flat, the first reflections and the echoes do not ([why](../../../audio.md#headphones)).
- **One level.** Forty sounds are under the mark in full, turning too, so there is no cheaper one.
- **In the [sound lab](../../../sample-game.md#the-sound-lab)**: P, a button on the panel, and `lab headphones on`.
- **What it costs**, roughly, on a busy machine: 215 µs of a 10 ms mix for 40 sounds, all told, and 490 while the head turns at every mix; 29 by speakers.

**Met by measure**, by the acoustics and audio suites:

- Forty sounds take under 0.6 ms, still and turning.
- Off, the mix is the same to the bit as before the change: 15 s of 24 moving sounds with a room, its walls, air, a door, a rule and a helmet, against the build before. Taken off again, it is the same as if they had never been on, once 20 ms have gone.
- A click from a side comes to each ear as the file has it, by whatever lengths the mix is cut in; one behind differs from one ahead, which by speakers are the same to the bit.
- Turning at up to 20 degrees a frame, passed by, thrown from side to side, and put on and off, a tone has no step: no more is left than the bend where a fade begins, two thousandths of the tone.

## What remains

- **By ear, in the lab, with headphones on:** `scripts/sound-lab.sh`, a voice in the hall, P, then eyes shut, turn and point ([how](../../../tuning-rooms.md#headphones)). Another's ears blur ahead from behind for some people, so a miss or two while standing still is no fault of the filters.
- **The time on a quiet machine:** `jettison_audio_tests -ns -tc="Headphones benchmark*"`, in Release.
- **ThreadSanitizer:** the audio suite has a case where they go on and off as a device's thread mixes. It has not been run under it.

**Done when** forty sounds take under 0.6 ms, and off changes no bit of the mix. By ear: the user points to a voice behind.

## Why

It costs over three times what the forty sounds themselves do, and is for whoever wears them: the user does at times, and wants it (2026-12-28).
The research, with its sources and what was tried: [environmental audio](../../../environmental-audio.md#hull-helmet-and-headphones). How to judge by ear is [there too](../../../environmental-audio.md#how-to-judge).
