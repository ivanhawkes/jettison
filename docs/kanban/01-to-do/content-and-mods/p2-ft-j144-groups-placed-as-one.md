---
title: 'Groups placed as one'
description: 'A thing made once and placed many times'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j133-decorated-station-interiors
---

A lamp with its light, its sound and its collision, authored once in a file of its own and placed as often as wanted.

<!--more-->

## Why early

A scene is one flat list of entities ([scenes](../../../scene.md#the-scene-and-its-file)), so a lamp of four parts
used forty times is a hundred and sixty records, each edited by hand. Every scene made before this is one to thin out
after it, and the rooms of [J133](../../00-epics/rendering/p4-ep-j133-decorated-station-interiors.md) are the first
with much in them.

## What remains

- **A group file:** the scene's own format, a list of entities with one root.
- **An entity that names one** gets its parts as children, their ids under its own, so two of a kind never clash and a
  reference inside a group stays inside.
- **Changes in place:** a placement may change named fields of a part, by the
  [patches](../../../files-and-mods.md#layering-definitions) mods use already.
- **Groups in groups**, with a loop refused by name.
- **Saving** writes the placement and its changes, never the parts.
- **Collision** is the simulation's, and a scene is presentation's. Whether a group also gives the game what to put in
  the world is to settle.

**Done when** the lounge's lamps are one group placed many times; one edit to its file changes them all, by hot reload
too; a mod patches it; and a scene saved is the scene loaded.
