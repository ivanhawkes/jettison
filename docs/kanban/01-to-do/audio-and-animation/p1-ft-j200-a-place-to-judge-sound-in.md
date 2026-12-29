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
- **The vacuum is the yard's, by a key**, and not a scene of its own: a scene's air is one for all of it, so the cabin stands in the yard and the air is let out, and the same engine is heard with air about it one second and none the next.
- **A frame's and a helmet's pitches are moved together**, by how high they are and how long they ring: eight pitches of three numbers each are for a file, not for sliders.
- **The panel changes what is loaded, not the files**: `Audio::Rooms::Define`, `AudioSystem::SetSurface`, and a room's bodies given the shapes of another surface, which are all made at the start.

- **A common room sets what a room is of as well as its ring** (2026-12-29): a stairwell that looked and stepped like a lounge would not be judged as one. It leaves the first echo by the size of the room stood in, and going through them all comes back to the room as it was loaded.

## What is built

The corridor, hall, lounge, washroom, clothes store, tunnel and yard, their doors, loudspeakers, plinths and the panel, with A and B, the save and a key to each room; and the cabin on a frame of its own in the yard, an engine bolted to it, the vacuum about it, the helmet, and the numbers of both: [the sound lab](../../../sample-game.md#the-sound-lab). The shapes are the engine's own and not Blender's, but for the furniture, which is the two rooms'. In the engine, [tuning by ear](../../../audio.md#tuning-by-ear) and [the mouse held](../../../ui.md#looking-about-by-the-mouse).

The user walked it and liked it, but could not tell what the panel's numbers did (2026-12-29). So there is [a guide for artists](../../../tuning-rooms.md), and the panel has its common rooms to start from, says what is pointed at in its words, shows the four numbers that matter most first, claps as a slider moves and puts one number back.

## What remains

- **A room tuned by the user on the new panel**, and what they say of the cards below.

A frame took 8.5 ms at 1440p on the 5060 Ti in Release with the machine busy (2026-12-29, before the cabin); on a quiet one it is still to be timed.

**Done when** the user has walked it, tuned a room, kept the numbers, and said of J185, J186, J187, J189 and J191 what holds and what does not.
