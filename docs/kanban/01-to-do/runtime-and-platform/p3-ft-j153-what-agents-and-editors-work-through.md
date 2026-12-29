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
- **What is read is told by one command** (2026-12-29): [`--describe`](../../../app-shell.md#a-description-of-what-is-read) prints
  each kind of file, component and definition, a game's own among them, with every field's type, limits and default.
- **What is wrong is told by one command** (2026-12-29): [`--check`](../../../app-shell.md#a-check-of-what-is-written) reads it all, draws
  nothing, and tells every fault with its file and line.
- **A way in to a running game** (2026-12-29): with `--listen`, a development build takes [console lines from this user's
  programs](../../../app-shell.md#a-way-in-to-a-running-game), and gives back what each printed. A release build has none of it.
- **What is at this pixel?** The console's `at <x> <y>` says which entity's body is there. What is drawn and has no body needs
  the renderer's object IDs read back, which is [J25](../rendering/p4-ft-j25-the-post-chains-leftovers.md)'s.
- **Changes show at once**: assets [reload](../../../files-and-mods.md) in development builds.
- **Pictures back**: any view [captured](../../../build-and-gates.md#seeing-the-app) with no screen, the same every
  run, and console lines run at chosen frames.

## What remains

**The trial, by an agent that has not seen the source.** Whoever built the above has made the scene, the mistakes and the
picture by these steps, which shows that they work and not that the description is enough. From the repository, with `clang-debug`
built:

```bash
trial=$(mktemp -d)
ground=$PWD/build/clang-debug/source/samples/ground/ground
"$ground" --describe --user-dir "$trial/user" > "$trial/describe.txt" 2> /dev/null
cp build/clang-debug/source/samples/ground/assets/scene/main.yaml "$trial/scene.yaml"
```

Then an agent started in `$trial`, told this and no more, the paths written out:

> `describe.txt` says what the program `<ground>` reads. Read only this directory, and no source. In `scene.yaml`, near the rover
> at the origin and in view of a camera 9 m behind it looking along -Z, add a wooden crate a metre wide standing on the ground,
> and a warm lamp that lights its side. Give the crate the shape `cube` and the lamp `lumens: -100` at first, check the scene with the
> program, and mend what it tells you. Then draw the scene to `picture.png` with
> `--gpu llvmpipe --window 960x540 --user-dir user` beside the flags the description gives, look at it, and say what you did and
> what you had to guess.

It passes if the picture shows both, the check's words were enough to mend the file, and nothing was read outside the
directory. What it had to guess is what the description lacks.

**Done when** an agent given the description alone, and no source, adds a lamp and a crate to the ground sample's
scene, has a mistake pointed out to it, mends it and shows the picture; and a release build has no way in.
