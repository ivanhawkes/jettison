---
title: 'Mods that serve other mods'
description: 'One exports functions, and others call them'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j225-what-mods-need-every-day
        - p2-ft-j230-the-players-mods-on-a-screen
---

One mod offers functions, values and events of its own, and others use them. The user's (2027-01-01): "one mod might provide library functionality that it can export and make available for other mods to consume". It comes after [the mods' screen](../../02-in-progress/content-and-mods/p2-ft-j230-the-players-mods-on-a-screen.md).

<!--more-->

## What exists

A mod may [require](../../../files-and-mods.md) another, which then is mounted before it. That is all: each script is a module by itself that imports from the engine alone, hears no other mod, and may not open another's documents or pictures.

**A library of plain functions needs nothing of this:** its author's C or Rust is compiled into each mod that wants it, today. What is made here is for what must be *one* at play: what several mods share and keep (a list of fights and their timers, one ledger of prices), and a service that is mended for all by one update.

## What remains

- **The library's definition says what it offers:** functions by name, events it sends, and values it publishes to other mods' panels, each with its shape, described as the game's own are. What is not listed is not to be had.
- **The user's asks for it by name,** as a capability like any other: `call:<mod>/<function>`, and `hear` for its events. So the definition alone says what a mod leans on, and one that asks for what the library has not got is refused as it loads, naming it.
- **Bytes are handed over, never memory.** Each keeps a memory of its own; the host copies, as it does between a script and itself, to the same limits.
- **Versions:** what is offered has a whole number, and a user names the one that it was written for. A library may offer two at once while others catch up. `requires` learns the oldest release that will do.
- **One that answers may take another's place:** a user may name the offer and not the mod, so that two libraries can serve the same thing and the player picks.

**Whose power it is.** A library acts by its own grants and never by its caller's, and is told which mod calls. So it could lend its own: a library that may send `Bid` and offers a function for it lets every mod that calls it bid. The [mods' screen](../../02-in-progress/content-and-mods/p2-ft-j230-the-players-mods-on-a-screen.md) therefore says what a mod can do by what it
leans on, and what the player has allowed a mod holds for what it has others do.

**Whose time it is.** The caller's: its budget is spent, so a library is not stopped for what others ask of it. Calls go so many deep, and one that comes round to a script already at work is refused. A library that traps gives its caller an error, and is stopped by its own count as now.

**As it stops.** Turned off or stopped while others lean on it, their calls give an error, which a mod may live with; the screen says who did. Turned on, they are told by an event.

**Sides:** a client's mod may lean on a client's or on one of both sides; one of the world on those of both sides alone. Only handlers, outside the step, at first: what is called inside the step would have to be the same on every machine, and waits until a game asks.

## Decided

The user's, 2027-01-01:

- **Functions, events and values alone, at first.** No mod may open another's files, which is what keeps one from copying or covering another's windows; and RmlUi keeps one table of templates for all. A library's style sheet, icons and panel parts are for later.
- **Shapes are the engine's reflected ones,** and not plain bytes with a number: the console, the docs and `--describe` list what each library offers, and one that does not fit is found as a mod loads.

**Done when** the test content has a library that keeps one list and two mods that use it, in C and in Rust; each sees what the other added; one asking for a function that is not there is refused by name; the library is turned off and on while both run; and a mod gets no power through it that the screen does not show.

**Feature doc:** [scripts](../../../scripts.md).
