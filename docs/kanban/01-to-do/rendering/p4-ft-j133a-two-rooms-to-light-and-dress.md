---
title: 'Two rooms to light and dress'
description: 'A corridor and a lounge the new work shows in'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j133-decorated-station-interiors
---

Two rooms in the test content, a corridor and a lounge, plainly lit, for the cards after this one to dress.

<!--more-->

## What remains

- **A corridor** from the station kit, which `scene/interior.yaml` has as the occlusion bench: its own scene, so that
  bench's figures stand.
- **A lounge**: a higher room with a window on space, seats, a table, a planter with nothing in it, and a door to the
  corridor. It tests what a corridor cannot: sunlight through a window, and a wide floor far from any lamp.
- **Each lamp, seat and table a [group](../../../scene.md#groups)**, placed as often as the rooms need it.
- **Each rings as itself**, a [room](../../../audio.md#rooms) of its own: a clap in the corridor and in the lounge are two sounds, and the door
  between them is crossed with no step. Left here by [J148](../../02-in-progress/audio-and-animation/p4-ft-j148-the-sound-of-a-room.md), which built the rooms.
- **Props authored in Blender** and exported as glTF, neutral and free to be shipped with the engine.
- Reference views of each, and each in the benchmark's list, so every later card has a before and an after.

**Done when** both rooms are drawn at reference views with today's lights, and their cost is measured.

**Why first:** what is wrong with a room lit as today is what the later cards mend. Its light is the whole scene's
sky, dimmed by [ambient occlusion](../../../rendering-effects.md#ambient-occlusion), and a glowing panel lights
nothing.

A game's own stations are its content: Manifest's may take what is made here, and the engine never needs them.
