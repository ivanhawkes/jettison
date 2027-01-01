---
title: 'What mods need every day'
description: 'Time, settings, keys, and finding things'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-01'
    due: null
    dependencies:
        - p0-ft-j224-screens-of-a-mods-own
    references: null
---

A damage meter, a practice timer and a trade ledger each want a few small things that a mod's script could not do: tell the time, keep what is the player's, have a key, and find what is in the world. With
[screens](../ui-and-localisation/p0-ft-j224-screens-of-a-mods-own.md) they are what the common mods of other games are made of (the user's, 2027-01-01).

<!--more-->

## What was built

Four capabilities, each granted by itself and useful without the rest, in C and in Rust.

- **`time`:** presentation's seconds, the step of the newest snapshot, and up to eight timers a script, a tenth of a second at the shortest. `Script.Ready`, for which no grant is asked, is a script's start
  ([scripts](../../../scripts.md#time-and-timers)).
- **`settings`:** bytes by key for the player, apart from every save, in one file beside the settings, written whole and durably ([scripts](../../../scripts.md#what-a-mod-keeps-for-the-player)).
- **`actions`:** keys of the mod's own, on nothing until the player binds them, listed with the game's bindings, and a console command by the mod's name ([scripts](../../../scripts.md#keys-of-the-mods-own),
  [UI](../../../ui.md#keys-of-the-mods)). The console's `bind` now lists the bindings too.
- **`find:<Component>`:** which entities have a component in the newest snapshot, 256 at the most an answer ([scripts](../../../scripts.md#reading-the-world)).
- **Scripts in a mod for the client alone,** under `ui/scripts/`, which no server loads, compares or asks for ([scripts](../../../scripts.md#a-script-of-the-clients-alone)).
- **The meter,** `source/test/mods/meter`, a client's own mod, which has the first three and a panel ([scripts](../../../scripts.md#a-meter)).

## What was decided

- **Each of them is a handler's alone.** An input is answered inside the step, so one that asks for any of them traps.
- **A mod's key gives way to everything,** and its binding is kept while it does; **its settings are the mod's,** shared by its scripts, and kept when it is taken out; **a find answers by pages.** Why, and what was turned down, is in
  [decisions](../../../decisions.md#scripts).
- **A client may have mods its server has not** (the user's): what a script asks for decides, and only an answer to an input is refused one of the client's ([decisions](../../../decisions.md#files-packs-and-mods)).
- **No rule on automation:** a timer may press what a key does, as the engine facilitates and each game restricts.

## Done when, and how it is met

The test content has a meter that:

- **adds up an event's amounts, and shows each one's share and rate a second as bars that move:** `MeterModTests.cpp`, by the C module and by the Rust one, on an event of the suite's;
- **is put away by a key of its own, and has its colour after a restart:** the same, over two runs on one player's files.

A player who has it joins a server that has not, over the engine's network, and it counts what the server tells (`MeterModTests.cpp`).

In the ground sample, drawn by the graphics card, the amounts came by the meter's own console command, since the sample has no event for scripts.

## What to know

- **The engine has no screen of bindings:** the console's list is the one there is. A game's own shows the mods' by `InputSystem::ActionsOf` and `HolderOf`.
- **A player's command sent by a client's script goes where a script of both sides' does,** into the world that client runs. A game that sends its players' commands to a server sends these by the same road, or they change only what that player sees until the server's word comes.
- **A script, a client's too, keeps the world's steps in the frame,** where a game asked for them beside it, as scripts run on the thread they were made on.
- **A panel that gains rows moves a little,** as its place is a share of the room beside it (J224).

## Left to others

- **Manifest, at its next pin:** its checked-in `source/game/host/tests/scripts/jettison_script.rs` wants writing again, as `Script.Ready`, `Time.Due` and `Action.Pressed` join every game's bindings. A server's loop should call
  `ScriptHost::Advance` once a turn, or no script there hears its timers.

**Feature docs:** [scripts](../../../scripts.md), [UI](../../../ui.md).
