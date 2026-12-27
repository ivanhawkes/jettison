---
title: 'Wheeled vehicles'
description: 'A car, a truck or a tank as data'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references:
        - p2-ft-j143-joints-between-bodies
---

A vehicle on wheels as a definition any game may use, in place of each writing its own.

<!--more-->

The ground sample's rover's wheels are the engine's (`physics/Wheels.h`), and their numbers a file: `defs/wheels` has
a kind of vehicle, `defs/tyres` what a tyre grips. `Physics::WheeledVehicles` steps every body with `Physics::Wheels`,
by its `FlightControls`, and shows its wheels, its speed and its engine's effort in the snapshot. One wheel's ray and
spring, its grip, and the drive shared out are functions a game may take singly. What each field is, is in
[physics](../../../physics.md#vehicles-on-wheels).

New to what the rover had: a handbrake, the drive's force by speed, wheels that steer, drive and brake by shares, and
grip by [surface](../audio-and-animation/p4-ft-j142-footsteps-by-surface.md).

**Decided** ([decisions](../../../decisions.md#physics)):

- The rover's own model, which keeps nothing, and not Jolt's vehicle; and what would make a game want Jolt's.
- The controls are the flight model's, the handbrake its demand down.
- A tyre names only the surfaces it is worse on. The rover's names none, so it drives as it did off the paving too; the
  truck's names grass and gravel.
- A definition is read as the world is made, as every other the simulation reads, and is not reloaded while it runs.

**Met:**

- The rover drives as it did. Five drives of it, on the level, over the course, on the bank, towing over the hills and up
  the hill, hash to the bits recorded from the sample's own wheels before the move. The hills' pinned world hash moved by
  bytes alone: with the new component, the service's record and the truck left out of the world, it was the old one.
- A [six-wheeled truck](../../../sample-game.md#the-vehicles) is four files of data and no code, driven over the course by
  the suite. F, a pad's triangle or the console's `board truck` gets into it.
- New hashes pin a cart, the truck's course and the rover's drives. They held with `Wheels.cpp` built at -O3 in
  the debug tree; the release build's own run is the gate's.

**Left:** what the [document](../../../physics.md#vehicles-on-wheels) lists: gears, a wheel's own spin, ground that moves or
is pushed, a bump stop, tracks. The trailer is the rover's alone. An engine's effort is shown, and no sound uses it yet. What
the wheels cost a step was timed on 2026-12-28, in release on one core of a 3900X: some 16 us a vehicle, the truck's six as the rover's four, of the sample's 119 us a step.
