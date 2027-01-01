---
title: 'The player''s mods on a screen'
description: 'Every mod by name, on or off, and why not loaded'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j05-packs-and-mods
        - p0-ft-j224-screens-of-a-mods-own
---

A list of all the mods there are, loaded and not, that the player turns on and off by name. The user's (2027-01-01): "users can control which mods they load and enable / disable".

<!--more-->

## What exists

`mods.yaml`, [the player's mod list](../../../files-and-mods.md#the-players-mod-list): every mod found, in mount order, each on or off, with a signed mod's key. The shell adds what is new and skips what is off. It is read as the game
starts and changed by hand, and what was refused is said in the log alone.

## What remains

- **The screen,** the shell's own as the saved games' is, over `mods.yaml`: each mod's name, version, author and a line on what it is, from its `mod.yaml`; whether it is on, and whether it is in fact loaded.
- **Why one is not loaded,** in the player's language and beside its name: off, another it needs is missing or comes after it, the engine is too old, its key is not the one pinned, its script does not load, it was stopped as the game ran.
- **On and off by name,** and up and down in the order, since a later one wins. A mod that others need says which as it is turned off. All off at once, for finding the one that is at fault.
- **When it takes hold:** a mod that is only screens and scripts of presentation comes and goes at once, its windows closed as it goes. One that changes content does so at the next start, and the row says so. Which is
  which is found from what it holds, not declared.
- **How far it may go is the player's,** by the areas the game names, each at nothing, look or act: the same setting that a [model at the game](../runtime-and-platform/p2-ft-j212-games-driven-by-an-ai-model.md#for-every-player) has,
  made once for both. Beside it, whether its windows may take the keyboard when they open by themselves: no, until the player says yes.
- **What it asks for,** from its scripts' definitions, in words: "shows its own windows", "sends the command Bid". A mod that asks for more than it did when it was turned on stays on, and the screen says what is new until the player has seen it ([mods are trusted by default](../../../decisions.md#files-packs-and-mods), the user's, 2027-01-01).
- **Found by typing,** as a list grows long; whole by a pad and by keys.
- **A save's mods:** a save that names one that is off or absent offers to turn on what is there.
- **In the console** too: `mods`, `mods on <name>`, `mods off <name>`.
- **A crash at the start** with a mod turned on last: the next start offers to leave it off.

One mod's panel over another's is not guarded against (the user's): the player arranges them, and turns off what is in the way.

**Done when** a player with no text editor turns off a mod, sees its windows go, turns it on and sees them come; reads why a third is not loaded; and finds a content mod waiting for the next start.

**Feature doc:** [files and mods](../../../files-and-mods.md#the-players-mod-list).
