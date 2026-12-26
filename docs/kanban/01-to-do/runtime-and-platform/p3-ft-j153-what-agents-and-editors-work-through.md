---
title: 'What agents and editors work through'
description: 'A description, a check and a way in'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

What an AI agent, or a game's own editor, needs of the engine to make levels, sounds and the rest: little, and most of
it here already.

<!--more-->

## Decided

The user's, 2026-12-27: the engine builds what makes things happen. How people make levels, sound events and the like
is for a game or its editor, and much of that work may be done better by an agent that knows the engine than by an
editor of the old kind. So no handles, panels, timelines or undo here, and no code that need not be written. Flotsam,
an empty entry point kept for an editor, is gone.

## What exists

- **Everything authored is text**: scenes, materials, definitions, sounds and shots, saved back [as they were
  loaded](../../../scene.md#authored-and-runtime-state).
- **Mistakes are told plainly**, with the file, the field and the line.
- **Changes show at once**: assets [reload](../../../files-and-mods.md) in development builds.
- **Pictures back**: any view [captured](../../../build-and-gates.md#seeing-the-app) with no screen, the same every
  run, and console lines run at chosen frames.

## What remains

- **A description of every component and definition**: its fields, their types, defaults and limits, written out from
  [reflection](../../../persistence.md) by one command, a game's own among them. An agent or an editor then never
  guesses, and no document has to be kept by hand.
- **A check alone:** a command that reads a scene or a definition, says what is wrong and draws nothing.
- **A way in to a running game:** console lines from another program, and their answers, on this machine and in
  development builds only.
- **What is at this pixel?** The entity drawn there, body or none, so that "that lamp" can be pointed at;
  [J25](../rendering/p4-ft-j25-the-post-chains-leftovers.md) has the note.

**Done when** an agent given the description alone, and no source, adds a lamp and a crate to the ground sample's
scene, has a mistake pointed out to it, mends it and shows the picture; and a release build has no way in.
