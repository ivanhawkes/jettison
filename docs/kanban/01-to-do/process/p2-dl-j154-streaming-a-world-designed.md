---
title: 'Streaming a world, designed'
description: 'A study: what a large open world asks of us'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ft-j136a-terrain
---

How a world too large to load at once would work here, settled on paper before terrain or anything else stands on the
answer.

<!--more-->

## Why now, and why only a design

Of all that a full engine may want this reaches furthest: scenes, saves, the simulation's step, the network and the
renderer. Building it waits for a game. Knowing its shape costs little and keeps what is built before it from standing
in the way.

## What exists

- One scene at a time, loaded whole behind a transition; the simulation goes on across scenes
  ([scenes](../../../scene.md)).
- [Geometry](../../../rendering.md#streaming-meshlets) and [textures](../../../rendering.md#streaming-textures) stream
  within a scene already, under budgets.
- Positions in double precision, in [frames](../../../coordinates.md), so size alone is no trouble.

## To answer

- **What is a piece?** A cell of a grid, a place by name, or a
  [group](../content-and-mods/p2-ft-j144-groups-placed-as-one.md). Who says when it is wanted?
- **The simulation:** what happens in a piece nobody is near? The world is one, the same on every machine, so a piece
  may not come and go by where a camera is.
- **Collision** has to be there before what stands on it, on the server for every player at once.
- **Saves:** what a piece holds when it is away, and what a new version of a piece does to one a player changed.
- **The network:** what a client is told of pieces it has not loaded.
- **The far view:** what stands for a piece before it comes.
- **Mods** that change one piece, or two that change the same.
- **What today's choices already make hard**, by file, with what to change now and what can wait.

**Done when** a document answers these, the user has read it, and the cards it calls for are written.
