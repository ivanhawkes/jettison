---
title: 'Wheeled vehicles'
description: 'A car, a truck or a tank as data'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j143-joints-between-bodies
---

A vehicle on wheels as a definition any game may use, in place of each writing its own.

<!--more-->

## What exists

The ground sample's rover drives on [wheels of its own](../../../sample-game.md#the-rovers-wheels): a ray a wheel, a
spring, a drive and a grip, worked out from nothing each step, so a save needs nothing more. Jolt has a vehicle with
an engine, gears, differentials, tracks and roll bars, which we do not use.

## What remains

- **Choose:** the rover's model moved into the engine, which is simple, keeps no state and suits a game that is not
  about driving; or Jolt's, which is fuller and has state to save, hash and rewind. Recommended: ours first, and
  Jolt's when a game about driving asks.
- **A definition:** where each wheel is, its size and travel, which drive and which steer, its grip and its brakes.
- **In parts a game can take singly:** the ray and spring of one wheel, its grip, and the drive that shares power out. A
  game with its own idea of an engine or of tyres replaces that part and keeps the rest.
- **On different ground**, a grip by [surface](../../03-done/audio-and-animation/p4-ft-j142-footsteps-by-surface.md).
- **What is seen and heard:** each wheel's height and turn in the snapshot, for the model and its engine's
  [sound](../../../audio.md#driven-sounds).

**Done when** the rover drives as it did from a definition, a six-wheeled truck is made by data alone, and steps are
the same to the bit across builds.
