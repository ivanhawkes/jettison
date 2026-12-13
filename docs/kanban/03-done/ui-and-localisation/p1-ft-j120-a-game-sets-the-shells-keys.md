---
title: 'A game sets the shell''s keys'
description: 'A game''s defaults, and one table to edit by'
date: '2026-12-13'
author: Ivan Hawkes
params:
    completionDate: '2026-12-13'
    due: null
    dependencies: null
    references:
        - p1-ft-j119-listen-for-the-next-input
---

A game could add a key to one of the shell's actions, or write over the player's choice of one, but not give it a
default of its own. The user's request, 2026-12-13: Manifest and other games override the keys the engine supports, and
let the player edit them.

<!--more-->

**Built.** `Input::InputSystem::SetDefaults`, called in `Game::Register`, and one table of
[the shell's actions](../../../ui.md#the-shells-actions), with how a game changes their defaults and its player the
bindings. It takes the place of the key table in the shell's document.

**Decided.**

- The engine has no screen of its own for it. A game lists the actions among its own controls, as Manifest does (L100).
- While a text field of the game UI has the focus, every key but Escape and the function keys reads as released to the
  actions. Only the saves screen's L was held back before, the one letter that did anything a player would mind; with
  *back* on B, typing a company's name could end the run.
- The saves screen names no key, since any may be on another.

**Met.** The `input` suite has new defaults replace the old under a player's override, come back when that is undone, and
stay out of the settings, and one bad binding refuse them all. The `app` suite composes a game that puts the quick save
on F6 in `Register`, where the shell's actions are already defined: the player's F7 stands over it after a restart, and
`unbind` comes back to F6. It types a letter that does nothing and a function key that acts. With the defaults added to
rather than replaced, and with the typed keys let through, those cases fail. The ground sample wants no other key, so it
has none.
