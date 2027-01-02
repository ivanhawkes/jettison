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
- **Help, hurt or ignore, told to whoever decides** (the user's, 2027-01-02): a script, a rule of the HUD's and a macro can all read what is hovered, whether by its body or its frame, and how it stands to the character who would act: one to
  help, one to hurt, or one to leave be. The game answers that, for each character of a team by itself, and says with it what the choice needs, such as alive, in reach and in sight. Nothing hovered is an answer too. What is read is the thing as
  the key went down, so a cursor that moves on does not change who is healed.
- **A list of choices on an action,** the first that fits taken: what is hovered, what is selected, one the player has named (the tank), oneself; each on conditions the game answers by a hook: friend, enemy, neutral, alive, in the
  group.
- **What does not fit is passed over, never an error:** a heal with an enemy hovered or selected goes on down its list to the tank or to oneself, and the enemy stays selected (the user's, 2027-01-02).
- **A macro** is such a list with the command each choice sends, made by the player as a line of text or in a panel, and bound to a key as any action is. Shared as text as a [display](../../03-done/ui-and-localisation/p2-ft-j228-hud-displays-that-react.md) is.
- **A rotation on one key:** each press does the next in a list, or the first in it that is ready and can be paid for, and the list begins again after a time, at a new target or as a fight ends.
- **One key for several characters,** each answering it in its own way. The user played five at once so in World of Warcraft (2027-01-02): a tank on two abilities, the ranged ones each on a rotation, a healer. Where a game lets one player have
  several, a press goes to all of them or to some, and each has its own list for it; five programs side by side would each need the press sent on, which is to be looked into first.
- **How far a macro goes is the game's to say,** and the engine sets no limit of its own (the user's, 2027-01-01: World of Warcraft's rules against playing by macro "don't apply to us"). It may be one command to a press, or
  several, with waits and conditions, or run by a rule with no press at all. A game that wants a press for each command says so in one place. What is sent is a command as any other: the server decides if it may be, and holds
  a player to so many a second, whether a hand, a macro, a mod or a [model](../../02-in-progress/runtime-and-platform/p2-ft-j212-games-driven-by-an-ai-model.md) sends them.
- **The player can see it and stop it:** what runs by itself is shown, and one key ends all of it.
- **Shown before it is pressed:** the hovered thing is marked, by the relation's colour and by more than colour.
- **By a pad,** with no cursor: what is hovered is what is nearest the view's middle, or is chosen in the frames by the pad.

**Done when** in the test game one key heals the hovered friend, by its body or its frame, strikes the hovered enemy, leaves one alone that is neither, by a list and again by a mod's script, and heals oneself with nothing hovered; a key that only heals does so with an enemy selected too, who stays selected; a player's own macro does the same from text; and one key has three characters of one player each do their own next thing.

**Feature doc:** [UI](../../../ui.md#actions-contexts-and-bindings).
