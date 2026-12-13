---
title: 'A game''s own user directory'
description: 'Settings, bindings and saves under the game''s name'
date: '2026-12-13'
author: Ivan Hawkes
params:
    completionDate: '2026-12-13'
    due: null
    dependencies: null
    references: null
---

The shell kept every game's player files under `jettison`, so a game's rebound controls shared one settings file with
the engine's own test programs, and a game's own settings needed a second file. The user's request, 2026-12-13.

<!--more-->

**Built.** `App::Game::UserDirectoryName` names the player's directories for a game: its settings and bindings, saves,
mods, log and crash reports ([the user's directories](../../../app-shell.md#the-users-directories)).
`App::Shell::UserSettings` and `SaveSettings` give the game the shell's one settings file, so there is one writer of it.

**Decided.** The engine's own programs (`render_test`, the ground sample, Flotsam) take live controls and name no
directory, so they keep `jettison`: a game's name replaces it, and neither file is read under the other. Nothing is
moved from the old place; the user keeps no saves.

**Met.** The `app` suite starts a game that names its directory, rebinds a control, keeps a setting and saves, and finds
all of it under the game's name and nothing under `jettison`; then the engine's shell, which reads and writes its own.
With the name ignored the case fails. Manifest is the first consumer (its L98).
