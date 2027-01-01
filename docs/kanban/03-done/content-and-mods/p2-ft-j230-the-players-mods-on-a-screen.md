---
title: 'The player''s mods on a screen'
description: 'Every mod by name, on or off, and why not loaded'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-01'
    due: null
    dependencies: null
    references:
        - p2-ft-j05-packs-and-mods
        - p0-ft-j224-screens-of-a-mods-own
---

A list of all the mods there are, loaded and not, that the player turns on and off by name. The user's (2027-01-01): "users can control which mods they load and enable / disable".

<!--more-->

## What was built

- **What the list knows** (`App::Mods`): each mod's name, author and line from its `mod.yaml`, whether it is on and whether it is loaded, and if not why, by name: another it needs is absent, off, later in the order or not loaded, the engine is too old, its key is not the one pinned.
  A mod stays where only a part of it is refused, and the script and what that lacks are named ([files and mods](../../../files-and-mods.md#the-players-mod-list)).
- **On and off as one plays** for a mod that is only screens, client scripts and strings: its windows and panels go and come. Any other waits for the next start, and says so. Which is which is found from what the mod holds.
- **The screen** (`ui/mods.rml`), on F10, the gamepad's right stick pressed or a game's menu, in the engine's four languages, and the same by the console's `mods`. What a mod needs, or what needs it, is one question with their names. It finds by typing, and turns all off and back.
- **How far a mod may go,** by the areas a game names (`App::Game::Areas`), each at nothing, look or act, and whether its windows take the keyboard as they open by themselves ([files and mods](../../../files-and-mods.md#how-far-a-mod-may-go)).
- **What it asks for,** in words, and what is new in that since it was turned on, until the player has seen it.
- **A start that does not finish** leaves out the mods that were new to it, and the next offers to leave them off or try again. **A save's mods** that are off or absent are named as it is loaded, and those that are here offered
  ([files and mods](../../../files-and-mods.md#a-start-that-does-not-finish-and-a-saves-mods)).
- **Before it, four findings of the UI's review** on mods' windows: whose a mouse button's release is, which window has the keyboard after another closes or is read again, a panel's own place and size, and a name used again after `Clear`.

## What was decided

In [decisions](../../../decisions.md#files-packs-and-mods), with what was turned down:

- **Mods are trusted by default** (the user's): every area begins at act, and one that asks for more stays on. A game may begin an area lower, or close it. Where a model begins is left to [J212](../../02-in-progress/runtime-and-platform/p2-ft-j212-games-driven-by-an-ai-model.md).
- **A start with a mod new to it is on probation for 120 frames,** a best guess.

## Done when, and how it is met

A player with no text editor:

- **turns off a mod and sees its windows go, turns it on and sees them come:** the ground sample with the meter, by the keys; `ModsScreenTests.cpp` and `ModsTests.cpp` do the same;
- **reads why a third is not loaded:** "It needs Map Tools, which is off.", in the ground sample in English and in German;
- **finds a content mod waiting for the next start:** turned on in the ground sample it said so, and the next start had it.

## What to know

- **No real gamepad was tried.** Its actions were, each put on a key of the keyboard: the screen opened, was gone over and closed by them.
- **A key of a mod turned off stays taken** until the next start, and a mod put in the folder is found at the next start.
- **The ground sample names no areas,** so the levels are seen in the suites alone. A game's own are its to name.
- **Japanese draws as boxes** in a program whose game brings no font for it ([UI](../../../ui.md)).
- **The engine has no screen of bindings:** the keys of a mod are shown here, read only, and set by the console.

**Feature doc:** [files and mods](../../../files-and-mods.md#the-players-mod-list).
