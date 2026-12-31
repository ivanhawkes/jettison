---
title: 'Aimed actions and macros'
description: 'A press goes to what is hovered, by its relation'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j228-hud-displays-that-react
---

A press acts on what the cursor is over, in the world or on the HUD, and one key does the right thing for a friend, an enemy, or no one. Waits for a game with targets that wants it.

<!--more-->

## The measure

The user's (2027-01-01), from World of Warcraft: a heal is cast on a player by hovering over them, or over their frame, and pressing. By whether that is a friend, an enemy or neither, another spell is used or another
target taken: the heal goes to the one hovered over, or to the main tank, or to oneself. Macros let a player write this for themselves.

## What remains

- **What is hovered,** one answer for the world and the HUD: the shell's pick, or a HUD element that carries a thing of the world, such as a frame in a raid's. The HUD's is taken first, as it lies over the world.
- **A list of choices on an action,** the first that fits taken: what is hovered, what is selected, one the player has named (the tank), oneself; each on conditions the game answers by a hook: friend, enemy, neutral, alive, in the
  group.
- **A macro** is such a list with the command each choice sends, made by the player as a line of text or in a panel, and bound to a key as any action is. Shared as text as a [display](p2-ft-j228-hud-displays-that-react.md) is.
- **One press, one command.** A macro never waits, repeats, or asks if an ability is ready, so it aims for a player and does not play for them. What it sends is a command as any other: the server decides if it may be.
- **Shown before it is pressed:** the hovered thing is marked, by the relation's colour and by more than colour.
- **By a pad,** with no cursor: what is hovered is what is nearest the view's middle, or is chosen in the frames by the pad.

**Done when** in the test game one key heals the hovered friend, by its body or its frame, strikes the hovered enemy, and heals oneself with nothing hovered; and a player's own macro does the same from text.

**Feature doc:** [UI](../../../ui.md#actions-contexts-and-bindings).
