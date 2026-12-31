---
title: 'A chat window'
description: 'Players write to each other, and copy and paste'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ft-j226-messages-between-players-mods
        - p0-ft-j224-screens-of-a-mods-own
---

Players write lines to one another: to one person, to a group, to all in a place. The user's (2027-01-01): Manifest needs one at some point, and a game like Oddkind is the better for one where text can be
copied and pasted back and forth. Not placed yet.

<!--more-->

## What remains

**The window,** a [panel the player arranges](../../02-in-progress/ui-and-localisation/p0-ft-j224-screens-of-a-mods-own.md) like any other:
- Tabs, each showing the channels the player picks, in colours of the player's choosing; lines not yet read are marked. It fades when nothing is said, and a key brings it up to write.
- **Copy and paste both ways:** any lines picked by the mouse, or one whole, and a paste of many lines kept as they are. The shell has the clipboard for a field already (`Ui::Clipboard`); picking text that is not in a field is new.
- Commands by a stroke: `/w name` to one person, and the game's own. Up brings back what was written. Names complete themselves.
- Writing in Japanese and the like needs the system's input method, which is to be looked at: Manifest has Japanese.

**What is behind it:**
- By the server, which stamps the sender and gives the line its time and order. Channels and who is in each are the game's, by the same hook as [mods' messages](p6-ft-j226-messages-between-players-mods.md): whichever is
  built first builds it.
- So many lines kept for one who joins or comes back, if the game wants it.
- Outside the step: in no replay and no hash.

**A line is another person's words, and not trusted:**
- Shown as plain text: no markup of it is read. A link to a thing in the game is a kind of its own, made by the game and checked by the server.
- Limits on a line's length and on lines a second.
- Each player can silence another, on their own machine, and it lasts. A game can turn chat off, whole or for a player, or allow friends alone, which a game that children learn with will want.
- What an [AI model that plays](../../02-in-progress/runtime-and-platform/p2-ft-j212-games-driven-by-an-ai-model.md) reads of it is given as others' words, and never as an instruction.

**Mods:** a script may hear and write a channel only where the game grants it. A pasted set-up of a HUD mod is offered to the player, and never put in by itself.

## Left to a game

What channels there are, who moderates and by what rules, words that are not allowed, and what is kept and for how long.

**Done when** three clients on a server write to one, to a group and to all; many lines are copied out of the window and pasted in another client with nothing lost; a silenced player stays so after a restart; and a line
full of markup is shown as it was written.

**Feature doc:** [networking](../../../networking.md) and [UI](../../../ui.md#the-game-ui).
