---
title: 'Rumble'
description: 'A pad that shakes when the game asks'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j157-tags-and-cues-anything-answers
    references: null
---

A gamepad's motors driven by the game: a landing, a hit, an engine.

<!--more-->

## What exists

Pads are read through GLFW, whose header at the version we pin (3.5.1) has no call that shakes one.

## What remains

- **Another way to the motors.** On Linux the kernel's force feedback, on the event device. It must find the same pad
  GLFW has, and the player must be allowed to write to it. Windows has its own; the code goes on [J84's
  list](../runtime-and-platform/p3-dl-j84-linux-only-code-for-the-windows-port.md).
- **Or a library for all input**, SDL for one, which has rumble, gyros and touchpads on every platform. A larger
  change; to weigh against the first.
- **A shake as data:** how strong, how low and how it fades, as an answer to a
  [cue](../../03-done/audio-and-animation/p2-ft-j157-tags-and-cues-anything-answers.md).
- **The player's choice:** a strength, down to none.

**Done when** the user's PS5 pad shakes on a landing by wire and by Bluetooth, stops when the game stops however it
stops, and a machine with no such device runs as it did.
