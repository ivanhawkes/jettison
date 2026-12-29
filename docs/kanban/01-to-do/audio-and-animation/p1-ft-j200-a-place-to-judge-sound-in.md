---
title: 'A place to judge sound in'
description: 'Rooms to walk through and tune while listening'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j180-environmental-audio-of-our-own
        - p4-ft-j185-sound-by-the-way-it-takes
        - p4-ft-j186-first-reflections-from-the-walls
        - p4-ft-j187-rooms-numbers-from-their-surfaces
        - p4-ft-j189-a-hull-heard-from-within-and-a-helmet
        - p4-ft-j191-the-sounds-that-matter-first
---

Rooms to walk through and tune while listening.

<!--more-->

## Why now

The user cannot settle the environmental audio from rendered files (2026-12-29): a room, a door and a wall are judged by walking about, and a number by hearing it change. The cards that wait on ears wait for this.

## The design

Settled from the code, 2026-12-29:

- **A sample of its own**, `source/samples/sound-lab`, and not a scene of the ground sample's: that one's keys drive a vehicle, and its hills would load each time a number is tried. It takes the ground sample's surfaces, steps and engine and the two rooms' furniture and lamps by staging them, so each has one home.
- **Walked by a physics character**, the capsule that walks the hills, seen from its eyes by a camera the game places after the rigs. The mouse looks: the shell had no way to hold it, so `Shell::HoldMouse` is new.
- **A door is a body that slides**, sent by a command as E is pressed, and how far open it is goes from the snapshot to the door that is heard. It is a slab in the wall with a surface of its own, so what a shut door lets by is a number like a wall's.
- **One table lays all of it** (`src/Plan.cpp`): the bodies, what is drawn, the rooms' boxes and the doors, so none can be out of step with the rest.
- **The panel changes what is loaded, not the files**: `Audio::Rooms::Define`, `AudioSystem::SetSurface`, and a room's bodies given the shapes of another surface, which are all made at the start.

## What is built

The corridor, hall, lounge, washroom, clothes store, tunnel and yard, their doors, loudspeakers, plinths and the panel, with A and B, the save and a key to each room: [the sound lab](../../../sample-game.md#the-sound-lab). In the engine, [tuning by ear](../../../audio.md#tuning-by-ear) and [the mouse held](../../../ui.md#looking-about-by-the-mouse).

## What remains

- **A place within a structure with a vacuum about it**, with something bolted to it, and a helmet to put on; and the structure's and the helmet's numbers on the panel, which the engine cannot change as it runs.
- **The user's own walk through it.**

**Done when** the user has walked it, tuned a room, kept the numbers, and said of J185, J186, J187, J189 and J191 what holds and what does not.
