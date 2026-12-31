---
title: 'HUD displays that react'
description: 'Rules for when a display shows, and how'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p0-ft-j224-screens-of-a-mods-own
---

A [HUD mod with no code](../../02-in-progress/ui-and-localisation/p0-ft-j224-screens-of-a-mods-own.md) shows a value. With rules it shows when it matters: a bar that lights up as it runs low, an icon that wakes as its ability is ready.

<!--more-->

## The measure

The user's own set-up in World of Warcraft, made in WeakAuras (2027-01-01). What is built has to be able to make it, by a document and rules alone:

- **Wings** either side of the player's figure: two large curved bars, one of health and one of mana, each lit up when it is close to critical.
- **Curves of five or six icons** round the wings, the abilities that count most, each with its wait running down and a sign as it is ready.
- **Frames for a group and for a raid,** a row or a cell a player: name, health, what ails them, who is out of reach; another layout as the group grows.
- **Chat and meters** dragged to where they are wanted.

## What remains

- **Rules in the document,** over what the game publishes: compare a value, a share of its most, a time left, or whether a thing is there; join them by and, or, not. A rule sets whether an element shows, a class it has, or a
  sound once as it turns true. No loops, no memory but how long a rule has been true, and a limit on how many run.
- **Nothing that flickers:** a rule may have two marks, one to turn on and one to turn off, and a least time it stays.
- **Ready-made pieces:** a bar that fills along a curve by a mask, a wait that sweeps round an icon, a row of elements set along an arc, a list that repeats a frame a member. Masks, gradients, filters and
  transforms are [drawn already](../../../ui.md#the-game-ui), so these are documents and styles, not new passes.
- **What a game publishes** for it: most and least beside each value; the time a wait ends rather than what is left, so that it moves smoothly with nothing sent; lists with a stable name a row.
- **A set-up as text:** a mod of this kind packed into a line that can be copied and pasted ([chat](../network-and-scripts/p6-ft-j227-a-chat-window.md)), shown to the player with what it asks for before it is put in. It holds no script.

## Later, and apart

A maker in the game, where the player adds a display, sets its rules and sees it at once. It is most of what made WeakAuras loved and by far the largest part, and it writes the same files.

**Done when** the set-up above stands in the test content with no script, its wings light and go out at their marks without flickering, and it goes out as text and back in to the same thing.

**Feature doc:** [UI](../../../ui.md).
