---
title: 'Mods that serve other mods'
description: 'One exports functions, and others call them'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-02'
    due: null
    dependencies: null
    references:
        - p2-ft-j225-what-mods-need-every-day
        - p2-ft-j230-the-players-mods-on-a-screen
---

One mod offers functions, values and events of its own, and others use them. The user's (2027-01-01): "one mod might provide library functionality that it can export and make available for other mods to consume". It comes after [the mods' screen](../content-and-mods/p2-ft-j230-the-players-mods-on-a-screen.md).

<!--more-->

**A library of plain functions needs nothing of this:** its author's C or Rust is compiled into each mod that wants it. What is made here is for what must be *one* at play, such as a list that several mods share and keep, and for a service that is mended for all by one update.

## What was built

All of it in [scripts](../../../scripts.md#mods-that-serve-other-mods), for handlers alone, outside the step:

- **The offer and the call.** A script's definition lists the functions it offers (`offers`), each with the type it takes and answers. Another asks for one by name, `call:<mod>/<function>`, and calls it by bindings that `script_bindings` writes for each library, in C and in Rust. The host copies what is handed over.
- **Events and values.** A library tells events of its own (`tells`), heard as `<mod>/<event>` at the end of the frame, and publishes values (`publishes`) that any mod's document shows under `data-model="mods"`.
- **Versions.** One is a name of its own, `add@2` beside `add`, and `requires: [larder>=1.1]` asks for a release of the whole mod or a later one.
- **Coming and going.** A library turned off gives its callers a failed call, which they may live with. `Mod.Ready` tells them when it is there, again after each return.
- **What a mod does through others,** on the mods' screen and the console's `mods`: a line for each library it leans on, all the way down. An area reached by a library alone is the player's to lower as any other ([files and mods](../../../files-and-mods.md#the-screen-of-the-mods)).
- **Three mods in the test content:** `larder` in C keeps one list, `basket` in C and `pantry` in Rust use it.

## What was decided

The user's, 2027-01-01: functions, events and values alone, with no mod opening another's files, and shapes that are the engine's reflected ones. The rest is in [decisions](../../../decisions.md), with what was turned down:

- **A library acts by its own grants, and what the player holds a mod to holds for the whole chain at work.** It ends with the call.
- **A library runs on its own fuel and its caller pays,** so that a caller with little left cannot have it trap midway and lose what it keeps for others.
- **Events wait for the end of the frame,** so that two mods that answer each other take a frame for each and never hold one up.
- **An offer that two libraries can answer** is left for [J242](../../01-to-do/network-and-scripts/p6-ft-j242-an-offer-two-libraries-can-answer.md), as there is no second library of a kind yet.

## Done when, and how it is met

By `ModsScreenTests.cpp`, over the three mods as built, and in the ground sample:

- **The library keeps one list and two mods use it, in C and in Rust, and each sees what the other added:** both panels show pears from the one and flour from the other.
- **One that asks for a function that is not there is refused by name:** "Its script basket is left out: it needs larder/remove, which that mod does not offer."
- **The library is turned off and on while both run:** they say that the larder is off, and have the list back once it is on, with no trap.
- **No mod gets a power through it that the screen does not show:** "Through Larder: keeps things for you from one game to the next" in the ground sample; commands, reads and a library's own library in the suite. `LibraryTests.cpp` holds that a command of an area lowered for the caller is not sent.

## What to know

- **Nothing tells a mod that a library has gone.** It finds out as its next call fails, so the two here ask once a second.
- **What a library does later, at an event of its own, is its own doing** and is not held to what its callers may do.
- **The ground sample names no areas,** so an area lowered through a library is seen in the suites alone.

**Feature doc:** [scripts](../../../scripts.md).
