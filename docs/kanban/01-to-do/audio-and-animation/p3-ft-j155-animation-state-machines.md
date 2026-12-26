---
title: 'Animation state machines'
description: 'What plays next, as data and not as code'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Which clip follows which, when and how, in a file: idle to run, run to jump, jump to land.

<!--more-->

## What exists

- [Tag-based control](../../../characters.md#tag-based-control): rules in order, the first that holds winning on each
  layer. It answers "what should play while this is so", and knows nothing of what played before.
- Blend spaces, layers, cross-fades, sync markers and clip events, all of which a state would play.

What is missing is order: a jump that must land, a combo, a door that opens before it is walked through. Each game
writes that in code today.

## What remains

- **States and the ways between them** in the control file, a layer choosing by rules or by a machine. One file and
  one player, not a second system beside the first.
- **A state plays** a clip, a blend space, or a machine of its own.
- **A way** is taken by tags, a value the game sets, the end of a clip or an event in it, with its fade and whether it
  may be broken off.
- **Presentation only,** as tags are: a rule of the game's never waits on an animation. What a game must know, such as
  that a swing has begun, is the simulation's own.
- **Never the only way:** a game may drive every layer from its own code, as now, or write a machine of its own over the
  same players.
- **To be seen:** which state each layer is in, and why it left the last, in the dev tools.

**Done when** the ground sample's walker stands, runs, jumps, falls and lands by a file with no code choosing; a
reload keeps the state it is in; and a hundred of them cost what rules do, give or take a measured share.
