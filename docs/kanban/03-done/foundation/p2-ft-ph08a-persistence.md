---
title: 'Persistence'
description: 'Phase 8a'
date: '2026-11-12'
author: Ivan Hawkes
params:
    completionDate: '2026-11-12'
    due: null
    dependencies: null
    references:
        - p2-ep-ph08-ui-audio-and-persistence
---

Phase 8a, persistence.

<!--more-->

## Work

Done 2026-11-12. Migrations as a chain of steps per format (`serialise/Migration.h`), each from one
version to the next, run by the readers given one: a binary step edits the archive as a document
(its table of names, through which a name is renamed everywhere, and its payload), a YAML step the
parsed tree, its lines kept for errors; a version newer than the build's or one the chain does not
reach is refused by name. The world's save migrates from version 1 (before services) to 2. A save
game (`sim/SaveGame.h`, `Jettison.Save` version 1): its info (the name, the engine version, when,
the world's clock, the galaxy's file and the system shown), the world's save and the game's
sections, each part versioned on its own. Definitions migrate ([decided](../../../decisions.md)).
Every whole-file write, the VFS's and the settings file's, is durable (`Core::WriteFileDurably`:
fsync, rename, the directory fsynced). The shell's settings and bindings in the XDG configuration
directory, apart from saves in the data directory, which is mounted writable over the base; a
joystick a binding names is named after its device by GUID (`input/Joysticks.h`); `bind`, `unbind`,
`save`, `load` and `saves` in the console, and F5 and F9; the shell's ship in a section of its own;
the smoke sequence gains a save stage.

## Exit criterion

Met: the sim suite loads a world saved by the phase 6d build at version 1 (`world-v1.save`, commit
`a5d0c83`), through its migration, into exactly the save this build makes at the same step, which
steps on to the pinned hash of the whole run; `save-v1.save`, the save game's first version, is kept
for every later build to load. The app suite rebinds an action and a joystick, restarts on the
settings file and finds both, and puts one back and finds that; in the shell, run headless twice on
one user directory, a key rebound in the console in the first run jumped in the second. The smoke
test saves and loads in both scenes, each loading back to the state hash saved, under validation.
