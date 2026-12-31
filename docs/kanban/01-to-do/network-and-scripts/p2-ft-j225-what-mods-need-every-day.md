---
title: 'What mods need every day'
description: 'Time, settings, keys, and finding things'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: 
        - p0-ft-j224-screens-of-a-mods-own
    references: null
---

Small things a mod's script cannot do yet, and that a damage meter, a practice timer or a trade ledger each want.

<!--more-->

## What remains

Each a capability of its own, granted as the others are, and each useful without the rest.

- **`time`:** the presentation's seconds and the step a handler runs after. Timers: an event at an interval or once, the shortest a tenth of a second, a few to a script. No input has it, since an input is inside the step.
- **`settings`:** keys kept for the player and not in a save, in the player's own directory by the mod's name, under the limits `store` has. A meter's colours and a lesson's best score outlast a game loaded again.
- **`actions`:** a key or a pad's button of the mod's own, declared in its definition, unbound until the player binds it, listed under the mod's name with the game's [bindings](../../../ui.md#bindings-as-settings). It never takes one the game
  has. And a [console](../../../ui.md#the-console) command by the mod's name.
- **`find:<Component>`:** which things in the newest snapshot have a component, so that a script need not have heard of each by an event: who is in my group, what is docked here. At most so many an answer. A client's
  snapshot has only what the server lets it see, so this tells a mod no secret.

## What exists

`store` keeps bytes in the save; `read:<Component>` reads a thing that is already known; events come as they happen ([scripts](../../../scripts.md)). A damage meter also needs the game to say that damage was done: an event it registers for scripts.

## Why

With [screens](../../02-in-progress/ui-and-localisation/p0-ft-j224-screens-of-a-mods-own.md) they are what the common mods of other games are made of (the user's, 2027-01-01).

**Done when** the test content has a meter: it adds up an event's amounts, shows each one's share and rate a second as bars that move, is put away by a key of its own, and has its colour after a restart.

**Feature doc:** [scripts](../../../scripts.md).
