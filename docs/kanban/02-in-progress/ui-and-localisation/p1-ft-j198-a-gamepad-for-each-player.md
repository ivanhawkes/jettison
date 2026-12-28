---
title: 'A gamepad for each player'
description: 'Several pads read apart, each a player''s'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Every gamepad read apart, so that a game on one screen can give each player their own.

<!--more-->

Asked for by Lexagon ([X09](../../../../../lexagon/docs/kanban/01-to-do/arena/p1-ft-x09-a-gamepad-for-each-player.md)), whose first version is played by two to four people on one machine (the user's,
2026-12-29).

**Built.** Each gamepad is read through GLFW's mapping under a number it keeps while it is connected (`Input::Pad`), and
every read of an action takes the devices of the player it is for (`Input::PlayerDevice`): all of them unless said, the
keyboard and mouse, or one gamepad ([several players](../../../ui.md#several-players)). `InputSystem::ConnectedPads` says
which there are, so one plugged in or pulled out, and the read asked of each says which one a button was pressed on.
The ground sample's `players 2` has two drive, a vehicle each ([the sample](../../../sample-game.md)).

**Decided.**

- A device on the read, and not an `InputSystem` a player ([decisions](../../../decisions.md#ui-input-and-localisation)).
- A gamepad's number is GLFW's slot. GLFW keeps a device's until it is disconnected, so nothing of ours has to tell two
  of one model apart, and the next one plugged in takes the lowest free.
- A binding, the input a text names, listening, and the joystick numbers are the first gamepad's as they were.

**Met so far.** The `input` suite feeds two pads and the keyboard and reads each apart, one pulled out reading as released in
the next poll while the other's press goes on; and contexts, rebinding and listening hold for a second pad. The `app`
suite's feed lets go of a gamepad that is gone. The `sample-ground` suite has two pads, and then the keyboard, join and
drive the rover and the truck. No test reads a real gamepad.

## What remains

Two gamepads driving two things on the user's machine, two of one model if there are such, and one pulled out and put back:

```bash
build/clang-debug/source/samples/ground/ground --run 'board truck' --run 'players 2'
```

The first to press A (a PS5's cross) has the truck, which the camera follows, and the second the rover, ahead of it to the
left. The triggers drive and the left stick steers.
