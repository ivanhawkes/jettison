---
title: 'Probes kept up by rays'
description: 'Bounced light that follows lamps and doors'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies:
        - p4-ft-j135a-rooms-lit-by-probes
    references:
        - p4-ep-j135-bounced-light
---

The probes' light worked out again a little each frame, so it follows the lamps, the doors and the sun.

<!--more-->

## What was built

- **Reading in less**: the light by probes is laid at half size in a pass of its own before the opaque pass (`probe-light`), which had paid 0.4 to 1.1 ms for it at 1440p on an RTX 5060 Ti.
- **Probes that follow**, at two levels and off (`--probe-updates`, `render.probeUpdates`): a lamp, the sun, a door or whatever else moves by a volume wakes them, and they rest once it is past. [How](../../../rendering.md#probes-follow).
- **A probe in a wall or all but on a surface is moved** as they are filled, and one a door or a crate has swallowed since is left out until it is free.
- **`sequence two-rooms-lamps`** puts the two rooms' lamps out and on again, glass and all.

What was settled, and why, is in the [decisions](../../../decisions.md#rendering).

## What it found

- **Averaging new rays cannot both follow and be still.** As the papers do it, a share that follows a lamp in half a second had a patch of the picture jump by 77 of 255 while a thing turned in the room, and taking a great difference for a change made it worse.
  Casting the same rays again, and taking on only what they bring otherwise, has none of that noise.
- **Most of the noise was highlights** of lamps on polished metal, met by one ray in hundreds. What a probe's ray meets is now rough at 0.6 or more.
- **A mean taken in a hundred small steps dimmed by 4%**, as half floats are cut and not rounded when they are stored.
- **The filling depended on what had loaded.** It waits now until nothing has streamed for three frames.
- **Swaying plants kept the lounge awake**, for 0.6 ms in every frame. A pose counts once a joint takes its model 0.1 m.
- **A leaf's back is not in the light that is laid**, so a leaf reads the probes itself, for 0.36 ms with a planter filling the view and nothing with none in it.

## Left out

- A probe is not moved for what comes after the filling: it is left out.
- A screen's picture, a level of detail, and a material changed in place do not wake them; a mesh given another material or colour does, as the sound lab's walls are.
- What a ray that meets nothing sees, a sharp mirror's among them, is the sky.

## Exit criterion, met

- **A lamp put out darkens the room within half a second**: a wall of the lounge has a twentieth of its light left after 0.1 s, and its own dark after 0.3. In the `render` suite for both levels, on again too.
- **With no flicker**: with a thing turning in the lounge without end, patches of 16 pixels go 2.4 of 255 from frame to frame at the most, and 2.1 in a still room, which is temporal anti-aliasing's own.
- **A door opened lets light in**, and shut leaves the dark: in the suite with a volume each and one over both.
- **The walls are still in a still scene**: no probe is given a ray.
- **Another view follows too**: each half of a window, and a camera's picture on a screen 100 m off. In the suite.
- **Both levels are measured**, roughly, beside other work: 0.6 ms and 1.4 ms for the two rooms' 575 probes at 1440p on an RTX 5060 Ti, 0.4 and 0.9 on a 5070 Ti, and under 1 ms by proportion for as many probes as `on` ever gives rays in a frame.
- **Reading was to cost 0.3 ms at the most, and does not quite**: 0.17 ms at the window, 0.26 in the corridor, 0.32 at the door and 0.43 in the lounge. It was nothing in the corridor before a ray's hit could be on a leaf (J133e).

**Feature doc:** [rooms lit by probes](../../../rendering.md#probes-follow).
