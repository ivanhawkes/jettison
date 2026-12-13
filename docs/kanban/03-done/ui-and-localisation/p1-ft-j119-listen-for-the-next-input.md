---
title: 'Listen for the next input'
description: 'For a game''s screen that remaps its controls'
date: '2026-12-13'
author: Ivan Hawkes
params:
    completionDate: '2026-12-13'
    due: null
    dependencies: null
    references: null
---

A game could rebind its actions, but only from text: no screen could ask the player to press the input they
want. The user's request, 2026-12-13, for Manifest's controls screen.

<!--more-->

**Built.** `Input::InputSystem::Listen`, `StopListening`, `Listening` and `TakeHeard`, which gives an
`Input::HeardInput` ([listening for an input](../../../ui.md#listening-for-an-input)). While it listens the shell
feeds every key, gamepad and joystick input, bound or not, and keeps the keys pressed from the game UI until they are
released, their repeats with them.

**Decided.**

- A gamepad's triggers read 0 to 1. At -1 when released, one could not be bound alone. Manifest's pair was the one
  binding that used them.
- The gamepad no longer answers to a joystick number as well, nor do the sensors under its GUID. It did both, so a
  DualSense's Triangle was also Joystick 1's button 2, and a control moved off one stayed on the other.
- An axis is heard past 0.6 of its travel rather than half: a button action is pressed at 0.5, and one heard there
  could tremble across it and press what it had just been bound to.

**Met.** The `input` suite hears a button pressed after listening began and not one held, a tap shorter than a frame,
and an axis by the way it moved but not a lever where it rests; nothing acts while listening, and the input heard
gives no press until it is released and pressed again. With held buttons heard at once the cases fail. The `app`
suite covers the keys kept from the UI, the triggers' range, the gamepad left out of the joysticks, and an unbound key
fed only while listening. GLFW's null platform has no joysticks, so the pads and sticks themselves are the user's
check. Manifest is the first consumer (its L99).
