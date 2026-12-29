---
title: 'A hull heard from within, and a helmet'
description: 'Sound through structure, and a tiny room'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j180-environmental-audio-of-our-own
---

What is bolted to a hull is heard through it, dull and from everywhere, and a helmet is a room of its own.

<!--more-->

## Built

- **[Structures](../../../audio.md#structures)**: an entity with `structure: <name>` carries to its rooms the sounds that say how much of them goes into it, `structure`, 0 unless they do. Dull by a low-pass and up to eight pitches of its own, as loud on both sides, and at no distance. How it sounds is data, `defs/structures`.
- **[A vacuum outside](../../../audio.md#a-vacuum-outside)**, where a scene has a structure and no `air`: nothing crosses it. The engine had no such rule, though the scene's document called a scene with no `air` a vacuum's. One with no structure is heard as before.
- **[A helmet](../../../audio.md#a-helmet)**: `SetHelmet`, by a definition under `defs/helmets`. All that is placed, and what rings about the listener, comes through its shell. What says `inHelmet`, the wearer's voice and breath, is within it, with the pitches of so small a space. A flat sound, a radio, is dry.
- **No bus, and no small room.** A bus of its own would take a sound off the one whose volume the player set, so what comes by the structure is by each sound's own. The engine's reverb begins at half a metre across, and a space of 25 cm has pitches and no echoes ([why](../../../decisions.md#audio)).
- **In the console:** `helmet <name>` and `helmet off`, and `rooms` says what structure the camera is in.
- **What it costs**, roughly, on a busy machine: 4 µs of a 10 ms mix for a structure with one sound fixed to it and 0.2 for each more, and 63 µs for a helmet that is on, with 40 sounds.

**Met by measure**, by the acoustics and audio suites:

- A sound outside that is not fixed is silent within, to the bit, by a shut door and an open one, and one fixed is the same sample on both sides wherever it is, and dull.
- From one structure to another a sound comes by open doors alone.
- As a sound is fixed and let go, the listener goes in, out and across, and a helmet goes on, off and gives way to another, nothing clicks.
- With none of it, the mix is the same to the bit as before the change, against the build before.
- The audio and acoustics suites run clean under ThreadSanitizer.

## What remains

- **By ear:** the takes in the primary's `build/show/hull-and-helmet`, whose README.txt says what to listen for. `4-blind.wav` is the test: twelve sounds, some bolted on and some not, with the answers in a file beside it. The numbers of both definitions are guesses until then.

**Done when** a sound outside that does not touch the hull is silent within, to the bit, and one bolted to it is dull and as loud on both sides. By ear: the user says what is bolted on and what is not, and is right.

## Why

Sound is heard as it reaches the listener, and in a vacuum the hull is all there is to carry it.
The research, with its sources and what was tried: [environmental audio](../../../environmental-audio.md#hull-helmet-and-headphones). How to judge by ear is [there too](../../../environmental-audio.md#how-to-judge).
