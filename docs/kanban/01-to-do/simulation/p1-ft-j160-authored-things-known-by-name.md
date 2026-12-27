---
title: 'Authored things known by name'
description: 'So a save and a changed level can agree'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-dl-j154-streaming-a-world-designed
        - p2-ft-j144-groups-placed-as-one
---

A wall, a door or a crate made from content remembers which content made it, so a level can be mended without
spoiling the saves made in it.

<!--more-->

## Why early

It is what a save holds, and each save a player keeps makes it dearer to change. Formats [change in
place](../../../decisions.md#persistence) until player testing, so before then it is cheap.

## What exists

A game makes its ground as the world starts (`source/samples/ground/src/Ground.cpp`), and the world's
[save](../../../persistence.md#the-worlds-save) then holds each still body as it holds a moving one. Nothing says
which content it came from. Move a step in the content and load an older save: the scene draws the step where it is
now, and the walker climbs it where it was.

## What remains

- **A component** naming the piece of content and the thing's name in it, saved, and none twice: a second is refused
  by name. A game that has none saves and hashes as it does now.
- **Finding one by it**, after a load too.
- **After a load**, the world and the content compared by name, on a server as in the shell:
  - a still thing is put where the content has it, made if it is new, and removed if it is gone;
  - a thing with a state keeps the save's, where it stands included;
  - a thing play destroyed stays gone, so the save keeps the names of those;
  - a thing with a state that the content dropped goes, the log naming it, unless the game says otherwise.
- **Which things are still** is the game's to say as it makes them.
- **Manifest** knows its entities by its own IDs. Whether it uses this for its decks and piers is to settle there.

The reasons are in [streaming a world](../../../streaming-a-world.md#saves), which needs this and is not needed for
it.

**Done when** the ground sample's steps are moved, one added and one taken away, and a save from before loads with the
steps as they are now and the rover where it was left; a thing destroyed stays destroyed; two loads of one save give
the same hash; and no pinned hash has moved but the sample's.
