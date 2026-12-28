---
title: 'Animation state machines'
description: 'What plays next, as data and not as code'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references: null
---

Which clip follows which, when and how, in a file: idle to run, run to jump, jump to land.

<!--more-->

Opened by the user on 2026-12-27, the aim being a full engine by then. The guide is
[a character's moves](../../../character-moves.md); how it works is in
[animation](../../../animation.md#tags-and-the-control-file), and why it is so in
[decisions](../../../decisions.md#animation-and-cinematics).

## What is built

- **A rule plays a machine** (`machine`), as it plays a clip or a blend space, so a layer keeps one player, and a rule above it
  breaks into any of its states. A state plays a clip, a blend space, or a machine of its own, laid out in its place as the
  file is read, 256 states at most.
- **A way out** asks for tags, for values over or under a number (`Animation::ValuesComponent`, and the velocity's own), for the
  clip's end or an event of it, and for all of it to have been so for a time (`after`); it has its fade, and `whole` has the
  fade finished before the next way is taken. The first open one is taken, one a frame.
- **The file read again**, a layer stays in the state of the same name, its clip where it was.
- **Refused as it is read**, naming the machine, the state and the way; and logged once for a file as it is played, a clip the model
  lacks, an event the clip lacks and a value the game has not set a second in (`SceneUpdateSystem::CheckControl`).
- **Refused by the cook** likewise, which reads each control file before it copies it and keeps the last good one, so a broken
  file stops there and not in the game.
- **Seen** in the Animation panel and by the console's `animation <entity>` (`Scene::DescribeControl`): the state, the last eight
  changes and what opened each, the tags and the values. `value <entity> <name> <number> | off` sets one.
- **The ground sample's walker** jumps as it runs and where it stands, falls and lands by its file. Its game sets
  `body.airborne` and `rise` and chooses nothing. `person.glb` gained Jump, Fall and Land (`scripts/make-test-models.py`).
- **Presentation alone:** nothing of it is saved, hashed or sent, and no pinned hash moved.

## As checked

- The animation suite: the file read, 24 broken ones and one too large refused; a jump, a fall with no jump, a landing stood up from
  and one run through, a turn, a rule over all of it, twice to the same bits; a fade broken off and one played whole; an event, an
  end, a clip that is not there and a state entered again; a machine in a machine; a file read again with its state, without
  it and without the machine.
- The scene suite: twelve people on the workers as on the caller, to the bit, and each fault of their file said once.
- The cook suite: a good file copied byte for byte, and one with a way to no state refused with its place in the file, the good one
  left in the output.
- The ground suite: the walker's states in order over its stroll, and none but the ground's on the steps and the ramp: no
  frame in the air was seen there, so its file asks no `after` of its fall.
- The reference views with the walker or a control file in them are unchanged to the pixel.
- **What it costs:** as rules do, to within what the runs differ by: a thousand people choose in 0.10 to 0.11 ms a frame
  either way, on one thread, and are posed in 3 ms (`control_benchmark`, Release, the 3900X, three runs each way in turn). The
  machine was not quiet: its load was 15 to 18 throughout ([the table](../../../character-moves.md#what-it-costs)).

**Exit criterion as met:** the ground sample's walker stands, runs, jumps, falls and lands by a file with no code choosing; a
reload keeps the state it is in; and a hundred of them, and a thousand, cost what rules do, to within what the
runs differ by.
