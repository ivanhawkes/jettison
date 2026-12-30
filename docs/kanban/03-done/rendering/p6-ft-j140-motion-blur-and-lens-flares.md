---
title: 'Motion blur and lens flares'
description: 'Two lens effects for shots and for play'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-30'
    due: null
    dependencies: null
    references: null
---

A shutter's blur along what moves, and the flare of a bright light in a lens.

<!--more-->

## What was built

- **Motion blur** along what the prepass says each pixel moved by: a shot's `shutter`, and in play `render.motionBlur`, `--motion-blur`, off as it comes. Tiles of the longest sweep, a pixel's own
  blur and what passes before it gathered apart at half size, and a mix at the frame's own ([motion blur](../../../rendering-effects.md#motion-blur)).
- **Lens flares:** five ghosts, a halo and a streak from the brightest of the frame at an eighth of its size, by a shot's `flares` or a camera's of the scene
  ([lens flares](../../../rendering-effects.md#lens-flares)).
- The bench of both, `scene/shutter.yaml` with the sequence `shutter`, and the reference views `motion-blur` and `lens-flares`.

## What was decided

- Depth of field, then motion blur, then bloom, then the flares; one level of each, the full one of motion blur being the recorder's many samples, in which it is
  left out ([decisions](../../../decisions.md#transparency-particles-and-post-processing)).
- What is transparent and particles go by the motion of what is behind them. J22's second drawing gives their depth and no motion, and costs 0.24 ms where there is no lens.
- A sequence tells the renderer of its cuts, and a change of view is told by its speed: a cut of under a kilometre was not known as one, and would have been drawn as a streak.

## Exit criterion as met

- A truss that turns past the camera is blurred along its turn and the posts before it are as sharp as with none: the render suite holds a still bar before a moving box, and a moving bar's
  edge, with and without, and both effects off to the same bytes. Told not to ask what is before what, or where the frame's edge is, the shaders fail all four of the new
  cases that draw.
- Off, no pass of either records anything, and the frame is not copied for them. The nine views of depth of field, particles, grades and the post bench did not move.
- The marks were 0.35 ms for the blur with the whole frame moving and 0.15 for the flares, at 2560 x 1440 on the RTX 5060 Ti. Measured with other work on the machine: the flares 0.12, and **the blur 0.39, over its
  mark**, with 0.06 more for the frame's copy where nothing else has made it. It was 0.77 before the tiles were taken in two steps and the mix left out what nothing passes over.
- **On a quiet machine** (three runs, 60 frames each, a frame of 2.1 to 2.2 ms): the blur 0.39 with the whole frame moving, from 5.6 s, and 0.30 from 11 s; the flares 0.12. So the blur is over its mark by 0.04, and is taken so: it is drawn for a shot with a shutter, or for a player who turns it on.
