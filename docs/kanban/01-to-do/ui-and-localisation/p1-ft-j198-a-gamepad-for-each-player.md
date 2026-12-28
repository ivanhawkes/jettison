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

## What exists

`GlfwInput` reads the first slot that is a gamepad (`GamepadSlot`, `source/engine/app/src/GlfwInput.cpp`) and feeds it as the one gamepad. Later
gamepads are left to the joysticks, by raw axes and buttons with no mapping. `InputCode` already numbers joysticks, and
`JoystickMap` keeps a number on a device, but tells two of one model apart by slot order alone.

## What remains

- Each connected gamepad read through GLFW's mapping under a number of its own. A binding that gives no number is the first, as now, so
  Manifest and the samples do not change.
- Actions read for one player: the same actions bound once, and read from the pad that player has. Weigh an `InputSystem` a player against
  a player's number on the read.
- What a game needs to assign them: which pads are connected, that one was plugged in or pulled out, and which one a button was pressed on. Who
  is given which pad is the game's.
- Two pads of the same model stay apart while they are connected.
- A test's run still reads none.

**Done when** the `input` suite feeds two pads and reads each player's actions apart, one pulled out reads as released while the other goes on, and
two gamepads drive two things in a sample on the user's machine.
