---
title: 'Correctives driven by the pose'
description: 'Shape weights from joint rotations'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies:
        - p2-ft-j53-poses-cross-fades-and-layers
        - p2-ft-j76-a-metahuman-through-the-pipeline
    references: null
---

Shape weights from joint rotations by radial basis functions.

<!--more-->

## What it is

Shape weights from joint rotations by radial basis functions, so poses the engine makes keep their
correctives; for characters that are not MetaHumans, whose correctives J81 evaluates.

**Needs:** [J53](p2-ft-j53-poses-cross-fades-and-layers.md),
[J76](p2-ft-j76-a-metahuman-through-the-pipeline.md)

**Touches:** —

**Design:** [characters](../../../characters.md#correctives-driven-by-the-pose), as built, with what was decided.

## What was built

- **The solver,** `Geometry::PoseSolver` (`geometry/PoseDriver.h`): each pose's share of a joint's rotation, by its
  swing or its twist, an exponential of the angle over a quarter turn, solved once, its shares 0 to 1 and 1 together.
- **The data,** a mesh's extras' `poseDrivers`, read, checked and solved by `GltfFile::Parse`, so at the cook and at
  a load alike, and written back by the cook (`GltfFile::PoseDrivers`, `MeshExtras`).
- **The weights,** in `Rig::MeshPoses`, from the pose as layers, fades, blend spaces, targets and control rigs leave
  it, in place of the rest's weights and under a clip's and the game's.
- **Content:** `models/elbow.glb`, made in Blender by `scripts/make-test-models.py`, its `poseDrivers` a custom property
  of its mesh that Blender's own exporter writes, with `animations/elbow.control.yaml` and `scene/elbow.yaml`.

## What was decided

- **Swing or twist, not the angle between quaternions,** so a forearm's roll does not undo its elbow. The swing is
  the angle between the ways the bone points, so nothing is taken apart that a half turn leaves undefined.
- **An exponential, not a Gaussian.** The Gaussian built first brought the far pose of three back past the last by
  4%, and needed a radius fitted to the poses. The change of rate at a pose is the price, as at a clip's linear key.
- **Solved at the read, not stored:** it is small, and a stored solve would be one more thing to check.
- **The rest is authored as a pose,** not assumed.
- **A clip that keys a shape keeps it, by its cover,** as the stage asked.
- **No add-on:** Blender's exporter carries the property as it is.

## The exit criterion, as met

- **The driven weights match reference values** at the drivers' poses and between them, and are held past them: the
  animation suite, on the cooked elbow, against values worked out by a script of their own. The geometry suite
  has each pose its own alone to 1e-6 for swings and twists unevenly spaced, a closed form along a hinge, and every
  axis turned through a whole turn with the shares 0 to 1, summing to 1 and without a jump.
- **Poses the engine makes:** a cross-fade, half a layer and a hand sent by IK each weigh the shapes as the bend
  they leave asks; sixteen elbows are the same to the bit on the worker pool as off it (the scene suite).
- **Refused at the cook and at a load,** naming the file, the joint and the reason: poses a degree apart or less, and
  every malformed form (the geometry and cook suites).
- **The reference view** `elbow`: bent by a cross-fade with its correctives and without, and bent by IK.

## Not checked

What it costs: other lanes were building. Clips whose glTF weights channel moves any shape of a mesh keep all of that
mesh's correctives, since the format keys them together; no asset of the art team's has been tried.
