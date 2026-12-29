---
title: 'Environmental audio of our own'
description: 'Tunable, and cheaper for slower machines'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Rooms, walls and distance heard as they are, by a library of the engine's own.

<!--more-->

## Why

The user heard [the sound of a room](../../03-done/audio-and-animation/p4-ft-j148-the-sound-of-a-room.md) on 2026-12-28, called it pretty good, and leans towards a
library of our own: it can be tuned, and it can hold other algorithms for slower machines. They asked for research into how far environmental audio can be pushed.

## What stands

[Rooms](../../../audio.md#rooms): a reverb of sixteen delay lines, each with one low-pass, whose first echo and decay follow the room. It lacks echoes off the nearest walls,
a decay for the lows apart from the highs, movement in its lines, and any room but the listener's: a clap in a cave is dry to someone outside.

## What remains

- **The cards below, in order**, each small enough to build and to hear, the first being what improves most for its effort. The [research](../../../environmental-audio.md) says why, and what it costs.
- **Levels:** one for a slow machine, one for every day, and one for good hardware, each with its cost for 10 ms of mix.
- **The signal processing by itself**, with nothing of miniaudio in it, so that it is tested, and could be used, alone.

What stays true of all of it: sound is heard as it reaches the listener, and space is silent.

**Done when** the steps the research names, and the user agrees to, are built, each measured and each heard by the user on their desk, on small speakers and on headphones.

## Cards

- [x] [The sound of a room](../../03-done/audio-and-animation/p4-ft-j148-the-sound-of-a-room.md)
- [x] [A room heard from outside it](../../03-done/audio-and-animation/p4-ft-j181-a-room-heard-from-outside-it.md)
- [x] [Sounds nobody hears, rested](../../03-done/audio-and-animation/p4-ft-j182-sounds-nobody-hears-rested.md)
- [x] [A smoother ring of three bands](../../03-done/audio-and-animation/p4-ft-j183-a-smoother-ring-of-three-bands.md)
- [x] [Air and echoes outdoors](../../03-done/audio-and-animation/p4-ft-j184-air-and-echoes-outdoors.md)
- [ ] [Sound by the way it takes](../../02-in-progress/audio-and-animation/p4-ft-j185-sound-by-the-way-it-takes.md)
- [ ] [First reflections from the walls](../../02-in-progress/audio-and-animation/p4-ft-j186-first-reflections-from-the-walls.md)
- [ ] [Rooms' numbers from their surfaces](../../02-in-progress/audio-and-animation/p4-ft-j187-rooms-numbers-from-their-surfaces.md)
- [ ] [The sound of a place at its best](../../01-to-do/audio-and-animation/p6-ft-j188-the-sound-of-a-place-at-its-best.md)
- [ ] [A hull heard from within, and a helmet](../../02-in-progress/audio-and-animation/p4-ft-j189-a-hull-heard-from-within-and-a-helmet.md)
- [ ] [Headphones](../../02-in-progress/audio-and-animation/p4-ft-j190-headphones.md)
- [ ] [The sounds that matter, first](../../01-to-do/audio-and-animation/p4-ft-j191-the-sounds-that-matter-first.md)
