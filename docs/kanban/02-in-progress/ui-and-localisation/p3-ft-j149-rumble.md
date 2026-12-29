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

## Built

- **[Rumble](../../../ui.md#rumble)**: a shake is a file in `defs/shakes`, how hard on each of the two motors, how long, how it fades and what its strength goes by, and answers a [cue](../../../cues.md). Several at once add up to a motor's most.
- **To the one it happened to**: the game says whose hands a cue is in, one gamepad of [several](p1-ft-j198-a-gamepad-for-each-player.md) or the one player's. Whoever is on the keyboard feels nothing.
- **The player's strength**, "Gamepad rumble" on the settings page, from 100 % down to none, in the four languages. A game with no shakes does not list it.
- **The motors** by the kernel's force feedback, on the event device GLFW itself has the gamepad open by, and on a thread of their own. Nothing is installed or set: logind already gives whoever sits at the machine the right to write to it. Its Linux code is on [J84's list](../../01-to-do/runtime-and-platform/p3-dl-j84-linux-only-code-for-the-windows-port.md).
- **The ground sample**: a thump as the lander lands, and a jolt as the vehicle driven hits something, drops or goes over the humps.

Why not SDL, and how the pad is found: [decisions](../../../decisions.md#ui-input-and-localisation).

**Met by test**, by the suites `app` and `sample-ground`, and with a gamepad made by `/dev/uinput`, no real one being connected:

- The ground sample, headless, shook the made pad as the lander landed, fading in steps to a stop. It stopped as the game quit, as the window lost the focus, and 0.2 s after `kill -9`; pulled out in the middle, the game went on.
- After a crash (`SIGSEGV`) the sample held the made pad for 21 s, while its report and core were written. A made pad does not time its effects. A real one's driver does, by the kernel's own code, and is asked for 0.5 s at a time, so it should stop by then: not shown.
- Two of one model are told apart, and one put in another's place is found.
- A pad that takes 200 ms to answer took 0.03 ms of the longest frame.
- A run with no gamepad, or one that cannot be shaken, goes on; the second says so once in the log.

## What remains

- **The user's PS5 pad**, by wire and then the same by Bluetooth. Press a button on it first, for the pad to be the device in hand, and leave the keyboard alone:

  ```bash
  build/clang-debug/source/samples/ground/ground --run '@8s lander up' --run '@14s lander down'
  ```

  - Some seconds after it starts down, the lander lands: one deep thump that dies away over three quarters of a second.
  - Right trigger to drive: nothing on level ground. Ticks over the yellow humps ahead to the right, a thump off the end of the ramp, a hard blow against a post. `--run 'board truck'` for the same in the truck.
  - In the middle of a shake: quit, `kill -9`, `kill -SEGV`, change window, pull the cable out. Each time it goes still, within half a second.
  - `ui/settings.rml` (`--run 'document ui/settings.rml'`) at 50 % is weaker, and at 0 % nothing.
- **Whether the strengths are right**: all are best guesses, in `source/samples/ground/assets/defs/shakes`.

**Done when** the user's PS5 pad shakes on a landing by wire and by Bluetooth, stops when the game stops however it
stops, and a machine with no such device runs as it did.
