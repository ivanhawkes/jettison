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

## What exists

[Muffling, occlusion and Doppler](../../../audio.md#muffling-and-occlusion). Every place sounds alike otherwise.
miniaudio's sources carry a reverb node beside the library (verblib, after Freeverb; public domain or MIT-0).

## What remains

- **A room** is an entity: a box, how long it rings, how bright the ring is, and how much of it there is. Out of every
  room there is none, which is right for space.
- **Two reverbs at most**, the room the listener is in and the one being left, faded one into the other by where the
  listener stands.
- **A source's share** by its distance, so a far voice in a hangar is mostly echo.
- **What is heard by radio** or in the listener's own helmet takes none.
- **Try verblib first**, by ear on the user's desk and on small speakers; a reverb of our own only if it falls short.

**Done when** a clap in the corridor, the lounge and outside are three sounds, the door between is crossed with no
step, and the mixer's cost is measured.
