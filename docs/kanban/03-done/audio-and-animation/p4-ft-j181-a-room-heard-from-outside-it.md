---
title: 'A room heard from outside it'
description: 'By its doors and its open mouths'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references:
        - p4-ep-j180-environmental-audio-of-our-own
---

A clap in a cave is heard to be in a cave by whoever stands outside it.

<!--more-->

## Built

- **Each sound rings in its own room**, one of three heard at once, and sends straight to that room's ring. Going from room to room it is eased out of the one and into the next.
- **[Doors](../../../audio.md#doors)**: `door-<name>` and `room-<sound>` empties in a model, or `door` and `room` with `mouths` in a scene. A door joins the rooms whose boxes it meets, so two ships that dock open on
  one another. A game opens one by its name (`Scene::DoorsComponent`), each time it changes and after a load.
- **The law:** `√(S / (S + 8πd²))` of the ring, S being the opening's area as far as it is open and d the distance; the same for a sound outside that rings within. 1 in the doorway, so no step. The ring comes from the door, and from all about in it.
- **A duck rule's `ring`** lowers the rings, tails too; what it lowers both ways it lowers once. 6 dB under speech in the test content.
- **[A guide for artists](../../../rooms-and-doors.md)**, the sample's cave and tunnel with their mouths, and `rooms on` drawing doors.
- **The mix**, 10 ms of 40 sounds, the least: 53 µs with one room, 62 with two, 71 with three (58 and 67 before). With none it is to the bit what it was.

**Heard by the user, 2026-12-28**, a walk into a tunnel, a hangar's door and speech in a hangar: "i think the reverb audio samples seem pretty good now. the doubled ones have a lot of room echo, but that might be
intentional and I presume we can tune each room independently. The -6db cut on it helped with voice clarity." So the rings stay as loud as they are, and each room is tuned by its own file.

**Walked as an artist does:** a hull from Blender with two `room-ship.cabin` and a `door-hatch`, moved, turned, scaled and hung on it, the second named `.001` by Blender, is read with each box where it was put (the cook
suite keeps the file); and `rooms on` in the sample draws the tunnel's three boxes on the tunnel.

**Done when** a clap in the tunnel, heard 10 m outside it, rings within 2 dB of the sum by area and distance; shutting the door takes it away with no step; and three rooms take under 150 µs for 10 ms of mix. By ear: the cave is heard to be a cave before one goes in.

**Met by measure:** a clap in the sample's tunnel is within 2 dB at 10 m, as one in a hall with a mouth of 100 m² is at 1, 10 and 50 m, going out and coming in. Shutting, opening and walking through have no step, by the bound the suite holds one to. Three rooms take 71 µs.

## Decided

- **The ring gives way to speech**, as music does (the user, 2026-12-28, and kept once heard): less than physics has it while somebody speaks, so that speech stays clear.
- **Doors are placed by hand**, as empties on the doorways in Blender (the user, 2026-12-28).
- **A model's empties are read from its rig**, not made into entities, and an artist's mouth is a door nobody shuts, with no property or suffix to get right.
- **A door onto a vacuum is the game's to keep shut**, and how far one is open is the game's to say again after a load.
- **A room two doors off is silent** until [J185](../../02-in-progress/audio-and-animation/p4-ft-j185-sound-by-the-way-it-takes.md).

## Why

The engine's rooms were heard from within alone, the largest thing missing: by the usual sums a hangar's ring is louder at its door than the clap that rings it.
The research, with its sources and what was tried: [environmental audio](../../../environmental-audio.md#a-room-heard-from-outside-and-doors). How to judge by ear is [there too](../../../environmental-audio.md#how-to-judge).
