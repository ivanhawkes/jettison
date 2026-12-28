---
title: 'First reflections from the walls'
description: 'Six, for the loudest eight'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j180-environmental-audio-of-our-own
---

A room is known by its first echoes, before it rings.

<!--more-->

## Built

- **[First reflections](../../../audio.md#first-reflections)**: the eight loudest sounds in the listener's room come back from its box's six sides, each as late as its way is longer, as loud as its way and the wall's three bands leave it, and from its own side.
- **Taken out of the ring and not laid over it** ([why](../../../decisions.md#audio)): what the six have, half at most, the ring does without.
- **None for the rest**, whose ring stays whole. The card had six shared by them; under eight louder sounds they would not be heard.
- **Nothing from an opening:** a mouth, an open door, the next box of the same room. A room with no door has no walls.
- **Fewer for a slow machine, or none:** the setting `audio.reflections`, and `rooms reflections <0 to 8>` in the console.
- **What it costs**, roughly, on a busy machine: 41 µs of a 10 ms mix for eight sounds times six, and 4 µs of the main thread.

**Met by measure**, by the acoustics and audio suites:

- A click comes back from each wall within half a sample of the geometry, from its side and as loud as its way says.
- Walked by at 1.5 m/s, run by at 10, round a bend, cut elsewhere, and as sounds join and leave the eight, the mix is no rougher than 1.5 times the same without them.
- A place is as loud with them as without, within 1.5 dB, in rooms from 2.4 m across to 24 by 40. In the middle of three small rooms no more than 0.45 of a click is a repeat of itself; one bare wall beside a sound would be 0.5.
- With no room, with one of no door, and with the setting at 0, the mix is the same to the bit as before the change: 15 s each of 24 moving sounds with a rule, air, an echo and occlusion, against the build before.
- The audio and acoustics suites run clean under ThreadSanitizer, one of their tests with a device's thread mixing as sounds come, go and move, a door swings and the setting changes.
- In the ground sample, claps along the tunnel differ with the setting at 0 and at 8 as it starts, and two runs at 8 are alike.

## What remains

- **By ear:** the takes in the primary's `build/show/first-reflections`, whose README.txt says what to listen for: steps and a voice walked to a hard wall and along it, with and without, the same in a carpeted room and in the tunnel, and claps in a cabin and a hangar with hardly a ring. By the numbers it is there and not large: 7 to 9 dB under a voice, 5 to 7 under steps. If it is not heard without swapping, the setting's default can be 0.

**Done when** the times are within a sample of the geometry, nothing clicks at 10 m/s, and it takes under 90 µs. By ear: a cabin and a hangar are told apart by a click with no tail.

## Why

Listeners could not tell six from all of them. The change is subtler than its fame, so it comes after the doors.
The research, with its sources and what was tried: [environmental audio](../../../environmental-audio.md#first-reflections). How to judge by ear is [there too](../../../environmental-audio.md#how-to-judge).
