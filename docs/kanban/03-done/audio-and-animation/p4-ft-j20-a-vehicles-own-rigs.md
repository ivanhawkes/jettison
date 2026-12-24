---
title: 'A vehicle''s own rigs'
description: 'Landing gear and hatches'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-25'
    due: null
    dependencies: null
    references: null
---

Rigs of a vehicle's own, such as landing gear and a hatch.

<!--more-->

## What was built

- **Moving parts in the simulation** (`physics/Parts.h`, `Physics::VehicleParts`): a vehicle's parts, named
  by a definition (`defs/parts/<name>.yaml`), each driven from 0, stowed, to 1, out, at its own pace by
  `Physics::DrivePart`, turned back part way, and asked for its state (`StateOf`: stowed, moving, out, held).
  Saved, hashed and shown in snapshots.
- **Events** for a game's rules and sounds: `PartStarted`, then one of `PartOut`, `PartStowed` and
  `PartStopped`. No sounds were added.
- **Weight on the feet**: a part's shapes are the body's while it is locked out.
- **The model's clips** posed from the snapshots (`App::PoseParts`), a rigid mesh on each bone, through the
  layers every rig's pose goes through; nothing in the renderer changed.
- **The ground sample's lander**, its model, its clips and its parts' definition made by
  `scripts/make-test-models.py`, on a pad, worked by the console's `lander` and `part` and seen by
  `sequence lander`.

## What was settled

- Where a part is belongs to the simulation; what it looks like is presentation's. The pace is the
  definition's `seconds`, as a server reads no model; the script writes them from the clip's length, and the
  ground suite holds the two together.
- A foot carries weight only while it is locked out, by the body's shape changing by name, which physics
  already made again; it costs a shape for each set of parts out, and the body made again twice a cycle. It
  locks out only where it has room, since gear unfolded under a hull lying on the ground pushed it down
  into the ground ([decided](../../../decisions.md#physics)).
- Dock clamps grip by the vehicle's definition, as before. A vehicle's `height` is measured with its gear
  out.

## The exit criterion, as met

The card set none; the task asked for parts driven out and back, reversed half way, saved half way and
loaded, two vehicles apart, thread counts and a part not there, which the physics suite's `PartsTests.cpp`
holds, and a consumer, which the ground suite flies, lands and compares with its model. The three reference
views of the ground sample are the same to the byte, and no pinned hash moved.

## What it leaves

- An event sound (`defs/sounds/`) is chosen by the event's type alone, so data cannot yet give the gear one
  sound and the hatch another: a filter by a field, for when sounds are made for them.
- A foot has no spring: the hull stands rigid on it.

**Feature docs:** [physics](../../../physics.md#a-vehicles-moving-parts) and
[animation and cinematics](../../../animation.md#a-vehicles-gear-and-hatch).
