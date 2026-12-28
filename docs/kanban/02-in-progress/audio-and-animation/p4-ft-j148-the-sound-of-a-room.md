---
title: 'The sound of a room'
description: 'Echo that a hangar has and a cabin has not'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

A hangar rings and a cabin is dull, and walking from one to the other sounds like it.

<!--more-->

## What was built

On 2026-12-28 ([rooms](../../../audio.md#rooms)):

- **A room** is `Scene::RoomComponent`, a box by its entity's transform with the name of an `Audio::RoomSound`, a definition under
  `defs/rooms`: `seconds`, `bright`, `amount` and `across`. `Audio::Rooms` says how much of each the listener is in.
- **Two reverbs** (`RoomNode`), each one room's until it is silent, crossed by equal power, let go in 50 ms. No flag for a cut was there to use, and with that none was wanted.
- **The reverb** is one class of the engine's own (`Reverb`), so verblib or another can be put behind `Tune` and `Process`.
- **Each positioned sound's share** by its distance, its muffling and its bus, `room` for one that takes less or none, and only for what can be heard.
- **The console's** `cue` and `rooms`, and in the ground sample a clap, a tunnel and a cave, and `sequence rooms` through both.

**Measured:** 40 sounds mix in 134 µs for each 10 ms with no room (136 before this card), 182 with one and 210 with two. With none, the mix hashes the same as the build
before this card's, with duck rules and without. A steady engine carried through both rooms has no click at their mouths, and ThreadSanitizer finds nothing.

## What remains

**The user's ear, which has the last word.** Nothing here has been judged by listening. In lane D's `build/j148`, WAVs at 48 kHz in 32-bit float:

- `listen-1`: a clap, a voice and an engine by verblib and by the engine's reverb, as loud as each other, in five rooms and outside.
- `listen-2`: the same three in the ground sample's cave, its tunnel and outside, near and at 9 m, and two walks through both, with claps and with an engine.

What to judge: `seconds`, `bright` and `amount` in the sample's two definitions; whether the ring is metallic, on the desk and on small speakers; and whether
it should be verblib's after all. The "voice" is the test content's three hummed syllables: a line of real speech would say more.

## What existed

[Muffling, occlusion and Doppler](../../../audio.md#muffling-and-occlusion). Every place sounds alike otherwise.
miniaudio's sources carry a reverb node beside the library (verblib, after Freeverb; public domain or MIT-0).

## What was asked

- **A room** is an entity: a box, how long it rings, how bright the ring is, and how much of it there is. Out of every
  room there is none, which is right for space.
- **Two reverbs at most**, the room the listener is in and the one being left, faded one into the other by where the
  listener stands.
- **A source's share** by its distance, so a far voice in a hangar is mostly echo.
- **What is heard by radio** or in the listener's own helmet takes none.
- **Try verblib first**, by ear on the user's desk and on small speakers; a reverb of our own only if it falls short.

**Done when** a clap in the tunnel, the cave and outside are three sounds, the way between is crossed with no step, the
mixer's cost is measured, and the user has heard it on their desk and on small speakers and has it as they want it. The corridor and the lounge are for
[J133a](../../01-to-do/rendering/p4-ft-j133a-two-rooms-to-light-and-dress.md), which has them to make.
