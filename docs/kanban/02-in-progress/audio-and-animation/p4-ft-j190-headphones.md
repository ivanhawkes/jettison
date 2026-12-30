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
- **What goes through it** is the placed sound itself, from the door where it comes by one, and through the shell where a helmet is worn. The rings, the structure, the wearer's own voice, what is flat and the echoes do not ([why](../../../audio.md#headphones)).
- **One level.** Forty sounds are under the mark in full, turning too, so there is no cheaper one.

**After the user's first try** (2026-12-30: behind was heard, the sides were not right):

- **Ours was looked at first**, at every degree round against what was measured of the dummy. The loudness between the ears was right. Two things were not, and are mended: the time between them, up to 36 µs out on the horizon and more below it, being found by the highs too, and then put on a whole sample, up to 21 more; now 9 at most. And a sound at the side was 1.6 dB louder in both ears than its place has it, by the mixer's pan.
- **The dummy's is a large head**: 828 µs at the side, more than any of the 17 people of the database we measured, who have 2 to 12 hundredths less.
- **[A head that fits](../../../audio.md#a-head-that-fits)**: four heads, the dummy and three people small, middle and large, 122 KB each, from the University of York's SADIE II, Apache 2.0 ([terms](../../../../assets/audio/ears/ears-Apache-2.0.txt), `scripts/make-ears.py`); a head's size, which is the time between the ears; and its shadow, how much quieter the far one is. `headphones head small`, `size 95` and `shadow 110` in the console, each kept.
- **The walls' first reflections come to each ear by itself**, of all eight sounds, by when and how loud in three bands it hears the wall's side. The studies find these worth most for a sound outside the head, and then the time between the ears; whose ears they are is disputed ([sources](../../../environmental-audio.md#hull-helmet-and-headphones)).
- **In the [sound lab](../../../sample-game.md#the-sound-lab)**: P, G for a sound that goes round you or stands to a side, J for what it plays; and on the panel the heads, the two numbers and a button for each place, all part of A and B.
- **What it costs**, roughly, on a busy machine, for 10 ms of mix and 40 sounds, the least of 3,000: 229 µs still and 304 to 490 over six runs turning at every mix, where speakers take 29; in a room with eight sounds' reflections 311 and 381 to 574, where speakers take 93. With the machine busier still, that last was up to 638. The reflections by the ears are some 20 of it.

**After the user's second try** (2026-12-30, with the above): "The audio positioning was vastly improved. It was probably good enough, though only thorough testing and knowing what I am doing would tell us that for sure."

**Met by measure**, by the acoustics and audio suites:

- Off, the mix is the same to the bit as before the change: 15 s of 24 moving sounds with a room and its walls, air, a door, a rule and a helmet, against the build before. Taken off again, it is the same as if they had never been on, once 20 ms have gone.
- A click from 30, 60, 90 and 120 degrees on each side, and from between those the file has, comes to the two ears within 10 µs and 1 dB, by octaves, of what the database has.
- The size moves the time and not the loudness, the shadow the loudness and hardly the time, for each head.
- Turning at up to 20 degrees a frame, passed by, thrown from side to side, put on and off, and another head and fit chosen as it plays, a tone has no step.
- The audio and acoustics suites run clean under ThreadSanitizer, one of their cases with a device's thread mixing as headphones go on and off, the head changes and sounds in a room come and go.

## What remains

- **By ear, five minutes, with headphones on**: `scripts/sound-lab.sh`, 2 for the hall, stand in its middle, P, Tab, then the five steps of [the guide](../../../tuning-rooms.md#headphones): round, left and right for the size, the shadow, whose head, and X against B. What it is left on is kept. If one head or size is plainly better, it could be the default.
- **The time on a quiet machine:** `jettison_audio_tests -ns -tc="Headphones benchmark*"`, in Release. In a room and turning at every mix, 29 degrees in a tenth of a second, it is near the mark on a busy one, and was once over it.

**Done when** forty sounds take under 0.6 ms, and off changes no bit of the mix. By ear: the user points to a voice behind, and to one at the side.

## Why

It costs several times what the forty sounds themselves do, and is for whoever wears them: the user does at times, and wants it (2026-12-28).
The research, with its sources and what was tried: [environmental audio](../../../environmental-audio.md#hull-helmet-and-headphones). How to judge by ear is [there too](../../../environmental-audio.md#how-to-judge).
