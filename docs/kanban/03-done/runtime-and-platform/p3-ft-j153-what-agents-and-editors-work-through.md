---
title: 'What agents and editors work through'
description: 'A description, a check and a way in'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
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
- **What is read is told by one command** (2026-12-29): [`--describe`](../../../app-shell.md#a-description-of-what-is-read) prints
  each kind of file, component and definition, a game's own among them, with every field's type, limits and default.
- **What is wrong is told by one command** (2026-12-29): [`--check`](../../../app-shell.md#a-check-of-what-is-written) reads it all, draws
  nothing, and tells every fault with its file and line.
- **A way in to a running game** (2026-12-29): with `--listen`, a development build takes [console lines from this user's
  programs](../../../app-shell.md#a-way-in-to-a-running-game), and gives back what each printed. A release build has none of it.
- **What is at this pixel?** The console's `at <x> <y>` says which entity's body is there. What is drawn and has no body needs
  the renderer's object IDs read back, which is [J25](../../01-to-do/rendering/p4-ft-j25-the-post-chains-leftovers.md)'s.
- **Changes show at once**: assets [reload](../../../files-and-mods.md) in development builds.
- **Pictures back**: any view [captured](../../../build-and-gates.md#seeing-the-app) with no screen, the same every
  run, and console lines run at chosen frames.

## The trial

On 2026-12-29 an agent that had not seen this work was given a directory with `--describe`'s text, a copy of the ground sample's scene and
the program, and was told to read nothing else. It was to add a crate a metre wide and a warm lamp near the rover, the crate first of shape
`cube` and the lamp first of -100 lumens, to mend what `--check` told it, and to draw a picture. **It passed**: `--check`'s words were enough to mend
both, the picture shows the crate and the lamp's light on it, and by its own account it read nothing outside the directory. The project's own instructions
were in its context, as they are in any agent's started here; it says that it used none.

What it had to guess or went without, and what was done about it the same day:

| What it lacked | Now |
| --- | --- |
| Which shapes there are, as `cube` was refused | A refused name is told with the names allowed, for every enumeration |
| Why its mesh then needed "a model or a shape", which it had | A part with a field that does not read is held to no rule about it until that is mended |
| That a box's scale is half its sides, which it had from a comment in the scene | The description says so |
| What materials and models there are | The description names them, and the files of each other kind |
| How to make the crate solid | There is no way in a scene file, and the description says so: what is solid is the game's |
| Whose view the picture is, and whether `--check` writes | The description says both |
| How bright a lamp must be by day: 30,000 lumens hardly showed, 150,000 did | [Light units](../../../rendering.md#light-units) say why |

The trial was not run again on what was mended.

**Done, 2026-12-29.** The criterion was: an agent given the description alone, and no source, adds a lamp and a crate to the ground sample's
scene, has a mistake pointed out to it, mends it and shows the picture; and a release build has no way in. The app suite, built for release, holds the second.
